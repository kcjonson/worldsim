#pragma once

#include <core/PagedVector.h>
#include <nav/MeshComponents.h>
#include <nav/NavMesh.h>
#include <globe/PatchableMesh.h>
#include <globe/ConstrainedDelaunay.h>
#include <globe/Cutting.h>
#include <globe/IdsByHash.h>
#include <globe/Place.h>
#include <globe/PlacePredicates.h>
#include <globe/SnappedOutline.h>
#include <globe/SpaceGrid.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// The game's globe::PatchableMesh with one thing more: ground has a kind, and the mesh has an edge between the two. An open
// outline with kSparseGround for its provenance is sparse ground, any other is detailed, and ground inside both is detailed.
// This is the prototype's own copy, because the game's mesh has no such edge and isn't changed for it. The rest is as it is
// there, but for onlyGrows, which nothing here uses.
//
// - An edge between the kinds is a fixed edge, as the edge of a blocked outline is.
// - The truth's search doesn't cross sparse ground, and a belief's does (KindSearch.h): colonists have the one, animals the
//   other.
// - Room to pass measured from detailed ground counts sparse ground as in the way in the width against everything, under a
//   blocker of its own that the truth holds and no belief does. So a colonist reads it, and an animal near the edge measures
//   for itself. From sparse ground, where only animals are, the kinds make no difference.
// - Labels are kept twice: of all ground, and of detailed ground alone.

namespace geometry::globe {

	// The provenance of an open outline that is sparse ground.
	constexpr std::int64_t kSparseGround = -1'000'003;
	// The blocker of a width sparse ground set. Never a face's.
	constexpr std::int64_t kSparseGroundBlocker = nav::kBlockerGroupTagBase - 1;
	// Stands in the cover of a triangle that is sparse ground, before kGroundToken.
	constexpr nav::RingId kSparseToken = -3;

	struct KindMeshArgs {
		std::int64_t			  maxClearanceMillimeters = nav::kDefaultMaxClearanceMm;
		std::vector<std::int64_t> componentOpenTags;
		bool					  hasSparseGround = false; // with none, labels are kept once
	};

	struct KindView;

	class KindMesh {
	  public:
		explicit KindMesh(const Planet& planet, const KindMeshArgs& args = {});

		// Edits that touch each other are made in one hole, and others one after another, so they may lie anywhere. An
		// outline edited twice takes the first edit, removes before moves, and one that isn't there takes none.
		//
		// A hole can't be wider than the ground a Frame can see. Edits that together would need a wider one are made one at
		// a time. One that still would, or whose outline SnappedOutline::canHold turns down, is refused and leaves the mesh as
		// it was.
		//
		// A door tags the triangle edge between its ends, or the pieces it is in where it crosses an edge of the cube, with its
		// opening and clear width wherever that edge exists, through every later patch. The lowest id tags an edge two doors
		// name. The triangles beside it count as changed, by kTriangleWidths. Doors come and go once the outlines have.
		//
		// A corner or a door's end that isn't a place on this planet throws std::invalid_argument, and nothing is changed. A hole that
		// can't be filled throws std::logic_error and leaves the mesh unfit for use; no input is known to do it.
		PatchReport applyPatch(const PatchEdits& edits);

		// Triangle and vertex ids are stable: a patch reuses those it frees, and leaves the rest as they were. Triangles run
		// counter-clockwise seen from above. A patch leaves their corridor widths to refreshWidths.
		const std::vector<Place>&			 vertices() const { return places; }
		const PagedVector<nav::NavTriangle>& triangles() const { return tris; }
		bool								 triangleLive(std::int32_t triangle) const { return live[index(triangle)] != 0; }
		std::int32_t						 liveTriangleCount() const { return liveTriangles; }

		// The outline edges a triangle's edge lies on, ascending; none for an edge that isn't fixed. An outline's edge where
		// ground runs on across it is not among them.
		std::vector<nav::EdgeSource> edgeSources(std::int32_t triangle, int edge) const;

		// The blocked outlines a triangle is inside, ascending, after kGroundToken.
		const std::vector<nav::RingId>& cover(std::int32_t triangle) const { return covers[index(coverIds[index(triangle)])].rings; }

		// What a triangle would be tagged if the blocked outlines over it that `isLeftOut` names weren't there.
		nav::FaceTags tagsWithout(std::int32_t triangle, const std::function<bool(nav::RingId)>& isLeftOut) const;

		const NavOutline& outline(nav::RingId ring) const { return outlines[index(ring)]->drawn; }

		// The live triangle that holds a place, its edges and corners included, and of several the one whose corners sort first,
		// whatever ids they have. -1 off the mesh.
		std::int32_t locate(const Place& place) const { return locateAmong(place, false); }
		// The same of detailed ground alone.
		std::int32_t locateDetailed(const Place& place) const { return locateAmong(place, true); }
		bool		 isDetailed(std::int32_t triangle) const { return detailedLive[index(triangle)] != 0; }

		// Live triangles near a box, and maybe some that aren't, ascending.
		std::vector<std::int32_t> trianglesNear(const SpaceBox& box) const { return triangleGrid.idsIn(box); }

		// Holds a live triangle, and all the ground in it.
		const SpaceBox& boxOf(std::int32_t triangle) const { return triangleGrid.boxOf(triangle); }

		// Whether an outline is detailed ground already, so that adding it as ground would be no use. A strip along its edge up to
		// kCoverSlackMillimeters wide may be missing: cutting moves an edge about that much. False for one canHold turns down.
		static constexpr double kCoverSlackMillimeters = 4.0;
		bool					groundCovers(const std::vector<Place>& corners) const;

		// The edge of detailed ground near a box: each link whose own box meets it, once, with the ground on its
		// left. A long link's box is wide, so some may pass the box by.
		std::vector<Segment> meshEdgesNear(const SpaceBox& box) const;

		// Brings every corridor width up to date, once for all the patches since the last call. The report lists the triangles
		// whose widths changed. A corner more than a quarter of the way round the planet from another of its triangle is
		// not supported.
		PatchReport refreshWidths();
		bool		widthsCurrent() const { return freshWidthTriangles.empty(); }

		// What path queries read (PathQuery.h).
		KindView view() const;

		// Brought up to date by every patch.
		const nav::MeshComponents& components() const { return labels; }
		// Of detailed ground alone.
		const nav::MeshComponents& detailedComponents() const { return hasSparseGround ? detailedLabels : labels; }

		// The blockers a group's tag stands for (nav::NavPolygon::blockerGroup); null when no outline carries it.
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const;

		const Planet& globe() const { return planet; }
		bool		  hasKinds() const { return hasSparseGround; }

		// The game's mesh of the same planet with nothing in it, for code that reads one only for its planet.
		const PatchableMesh& planetOnly() const { return empty; }

		// Moves on every patch, to a value no mesh has had before.
		std::uint64_t epoch() const { return patchEpoch; }

		// Checks all of it; the first thing wrong, or nothing.
		std::string validate() const;

	  private:
		class Patch;
		struct Change;

		struct Outline {
			NavOutline				  drawn;
			SnappedOutline			  snapped;
			SpaceBox				  box;
			std::vector<std::int32_t> lines; // per edge
		};

		// An outline's edge, whole, as it was drawn.
		struct Line {
			nav::RingId	 ring = nav::kNoRing;
			std::int32_t edge = 0;
			std::int32_t openLinks = 0;	  // how many of its links have a side that isn't ground
			std::int32_t sparseLinks = 0; // how many have a side that isn't detailed ground
		};

		// A piece of the cut, in the mesh or not.
		struct Link {
			Place						from; // the lesser of its two
			Place						to;
			std::vector<LinkSource>		sources;			// by line id
			bool						groundLeft = false;
			bool						groundRight = false;
			bool						detailedLeft = false;
			bool						detailedRight = false;
			bool						fixed = false;	   // an edge of the mesh
			bool						walled = false;	   // while a patch runs: whether it is in the filling
			std::int32_t				touchedAt = -1;	   // while a patch runs: where the patch keeps how it was
			std::array<std::int32_t, 2> halfEdges{-1, -1}; // the triangle edges on its left and right, as triangle * 3 + edge
		};

		struct Cover {
			std::vector<nav::RingId> rings;
			nav::FaceTags			 tags;
			std::int32_t			 uses = 0;
		};

		// What buildConstrainedDelaunay works in, which a copied mesh starts without.
		struct Workspace {
			CdtWorkspace storage;

			Workspace() = default;
			Workspace(const Workspace& /*other*/) {}
			Workspace(Workspace&&) noexcept = default;
			Workspace& operator=(const Workspace& /*other*/) { return *this; }
			Workspace& operator=(Workspace&&) noexcept = default;
			~Workspace() = default;
		};

		using LinkEnds = std::pair<Place, Place>;
		static std::size_t hashOf(const LinkEnds& ends) { return std::hash<Place>{}(ends.first) * 31 + std::hash<Place>{}(ends.second); }

		static std::size_t index(std::int32_t id) { return static_cast<std::size_t>(id); }
		static int		   next3(int at) { return at == 2 ? 0 : at + 1; }

		bool blocked(const LinkSource& source) const {
			return outlines[index(lines[index(static_cast<std::int32_t>(source.line))].ring)]->drawn.blocked;
		}
		bool isDetailedGround(nav::RingId ring) const { return isDetailedGround(outlines[index(ring)]->drawn); }
		static bool isDetailedGround(const NavOutline& outline) { return !outline.blocked && outline.provenanceId != kSparseGround; }
		// Whether a source makes its link an edge of the mesh.
		bool makesEdge(const Link& link, const LinkSource& source) const {
			return link.groundLeft != link.groundRight || blocked(source) ||
				   (link.detailedLeft != link.detailedRight &&
					isDetailedGround(lines[index(static_cast<std::int32_t>(source.line))].ring));
		}
		// -1 for none.
		std::int32_t linkWith(const LinkEnds& ends) const;
		std::int32_t vertexAt(const Place& place) const;

		// Whether these changes can be made in one hole.
		bool fits(std::span<const Change* const> changes) const;
		// Which of the changes touch, each group in order.
		static std::vector<std::vector<Change*>> touching(std::vector<Change>& changes, PatchReport& report);
		// Makes one that is too wide to be made with others, unless it is too wide alone.
		bool applyAlone(Change& change, PatchReport& report);

		// Whether a link's sources and ground make it an edge of the mesh.
		bool		 belongs(const Link& link) const;
		SpaceBox	 triangleBox(std::int32_t triangle) const;
		// The links detailed ground ends along whose own boxes meet a box, ascending.
		std::vector<std::int32_t> edgeLinksNear(const SpaceBox& box) const;
		const Place& corner(std::int32_t triangle, int at) const { return places[tris[index(triangle)].v[static_cast<std::size_t>(at)]]; }

		// Ground of either kind, or detailed ground alone.
		bool groundBeside(const Place& from, const Place& to, Side side, bool detailedOnly) const;
		// For a triangle no fixed edge enters.
		bool					 groundIn(std::int32_t triangle, bool detailedOnly) const;
		std::vector<nav::RingId> coverBeside(const Place& from, const Place& to, Side side, bool isDetailed) const;
		std::int32_t			 locateAmong(const Place& place, bool detailedOnly) const;

		std::int32_t  useCover(const std::vector<nav::RingId>& rings);
		void		  dropCover(std::int32_t cover);
		nav::FaceTags tagsOf(const std::vector<nav::RingId>& rings) const;

		// Which of a link's half edges a triangle's edge is.
		std::size_t sideOnLink(const Link& link, std::int32_t triangle, int edge) const {
			return corner(triangle, edge) == link.from ? 0 : 1;
		}
		void		 setEdge(std::int32_t triangle, int edge, std::int32_t neighbor, std::int32_t link);
		std::int64_t provenanceOf(const Link& link) const;
		void		 legalize(std::vector<std::pair<std::int32_t, int>>& stack, std::vector<std::int32_t>& flipped);
		void		 flip(std::int32_t triangle, int edge);

		nav::TriangleTable triangleTable() const;
		nav::TriangleTable detailedTable() const;
		// The end of a patch: what it changed is in `report`.
		void settle(PatchReport& report);
		// Adds the corners, as triangle * 3 + corner, of triangles older than the fresh ones whose widths may have changed.
		void findStaleCorners(std::vector<std::int32_t>& stale);
		// Whether it changed any.
		bool applyDoorTags(std::int32_t triangle);
		void editDoors(const PatchEdits& edits, PatchReport& report);
		// The edges a door's line runs along: one, or two or more where it crosses an edge of the cube and is split.
		std::vector<LinkEnds> edgesOf(const DoorPortal& door) const;
		// Of what validate checks: widths, labels, doors, and groups.
		std::string validateReads() const;
		std::string validateLabels(bool isDetailedOnly) const;

		Planet		  planet;
		PatchableMesh empty;

		std::vector<std::optional<Outline>> outlines;
		std::vector<nav::RingId>			freeOutlines;
		SpaceGrid							outlineGrid;

		std::vector<Line>		  lines;
		std::vector<std::int32_t> freeLines;
		SpaceGrid				  lineGrid;

		std::vector<Link>		  links;
		std::vector<std::int32_t> freeLinks;
		IdsByHash				  linkAt; // by hashOf its ends

		std::vector<Place>		   places;
		std::vector<std::int32_t>  placeUses;	 // corners of live triangles
		std::vector<std::int32_t>  fixedLinksAt; // how many end there
		std::vector<std::int32_t>  scratchAt;	 // while a patch runs: which place of the filling it is, or -1; refreshWidths' too
		std::vector<std::uint32_t> freePlaces;
		IdsByHash				   placeAt;

		PagedVector<nav::NavTriangle>			 tris;
		PagedVector<std::array<std::int32_t, 3>> edgeLinks; // -1 for an edge that isn't fixed
		PagedVector<std::int32_t>				 coverIds;	// -1 for a triangle that isn't live
		PagedVector<std::uint8_t>				 marks;		// a patch's, or refreshWidths', and zero between them
		std::vector<std::int32_t>				 freeTriangles;
		std::int32_t							 liveTriangles = 0;
		SpaceGrid								 triangleGrid;

		std::vector<Cover>								 covers;
		std::vector<std::int32_t>						 freeCovers;
		std::map<std::vector<nav::RingId>, std::int32_t> coverOf;

		Workspace	  workspace;
		std::uint64_t patchEpoch = nav::nextMeshGeneration();

		// What routes, widths, and labels need.
		std::int64_t			  maxClearance;
		bool					  hasSparseGround;
		PagedVector<std::uint8_t> live; // 1 for a live triangle, by id
		PagedVector<std::uint8_t> detailedLive; // 1 for a live one of detailed ground
		nav::MeshComponents		  labels;
		nav::MeshComponents		  detailedLabels;

		// The outline carrying each blocker group, by the group's tag.
		std::unordered_map<std::int64_t, nav::RingId> blockerGroupOutlines;

		std::vector<std::optional<DoorPortal>>		 doors;
		std::vector<nav::DoorId>					 freeDoors;
		std::map<LinkEnds, std::vector<nav::DoorId>> doorsAt; // ascending ids

		nav::WidthSearch		  widthSearch;
		std::vector<std::int32_t> freshWidthTriangles; // made since refreshWidths
	};

	// The mesh as path queries and width searches read it, good until the next patch; resolved() is good now.
	struct KindView : nav::TriangleTable {
		using Point = Place;

		const KindMesh*		mesh = nullptr;
		nav::ViewArray<std::uint8_t> detailed;

		bool isDetailed(std::int32_t triangle) const { return detailed[static_cast<std::size_t>(triangle)] != 0; }

		const Place&					 vertex(std::uint32_t id) const { return mesh->vertices()[id]; }
		KindView							 resolved() const { return mesh->view(); }
		std::int32_t					 locate(const Place& place) const { return mesh->locate(place); }
		const nav::MeshComponents*		 components() const { return &mesh->components(); }
		bool							 widthsCurrent() const { return mesh->widthsCurrent(); }
		std::uint64_t					 epoch() const { return mesh->epoch(); }
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const { return mesh->blockerGroup(tag); }
	};

} // namespace geometry::globe
