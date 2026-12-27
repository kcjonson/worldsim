#pragma once

#include "KindLabels.h"
#include "SharedIndex.h"
#include "SharedVector.h"

#include <globe/ConstrainedDelaunay.h>
#include <globe/Cutting.h>
#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <globe/PlacePredicates.h>
#include <globe/SnappedOutline.h>
#include <globe/SpaceGrid.h>
#include <nav/NavMesh.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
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
//
// It can be kept in versions too (fork), which share all memory a patch didn't change. In place it is one version that never
// ends, and nothing in it is shared.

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
		// For a mesh that is forked: ids by block, or each patch would copy more pages the longer the play (SharedFreeIds). They
		// settle ties, so a mesh changed in place keeps the game's order.
		bool		 isInVersions = false;
		std::int32_t areas = 1; // that forks can be made in side by side
	};

	// What a patch works in beside the mesh. All of it is at rest between patches, so one can serve any number of versions of
	// a mesh, one after another.
	struct KindWorkspace {
		CdtWorkspace			  cutting;
		std::vector<std::uint8_t> marks;	   // by triangle: a patch's, or refreshWidths', and zero between them
		std::vector<std::int32_t> scratchAt;   // by vertex: which place of the filling it is, or -1; refreshWidths' too
		std::vector<std::int32_t> linkTouched; // where the patch keeps how a link was, or -1
		std::vector<std::uint8_t> linkWalled;  // whether a link is in the filling
		nav::WidthSearch		  widthSearch;
		LabelScratch			  labels;

		// Keeps what is there.
		void growTo(std::size_t triangles, std::size_t places, std::size_t links);

		// Of what is as long as the mesh. The rest is as large as the widest patch.
		std::int64_t bytes() const;
	};

	struct KindView;

	class KindMesh {
	  public:
		explicit KindMesh(const Planet& planet, const KindMeshArgs& args = {});
		// Shares nothing with the other.
		KindMesh(const KindMesh& other);
		KindMesh(KindMesh&&) = default;
		KindMesh& operator=(const KindMesh&) = delete;
		// For two that came from one mesh, as they count their memory together.
		KindMesh& operator=(KindMesh&&) = default;
		~KindMesh() = default;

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

		// The next version is made in these steps, and until the last it is its maker's alone:
		//
		//   fork         from one that is finished, which never changes again
		//   patchGround  applyPatch without the labels, which are of the whole mesh and not of the ground patched
		//   refreshWidths
		//   finish
		//
		// Any number can be made at once from one mesh. For one to take over another (KindMeshJoin.cpp) each needs an area of its
		// own, which has its own ids to give, so that two forks never give out the same.
		std::unique_ptr<KindMesh> fork(std::shared_ptr<KindWorkspace> workspace, std::int32_t area = 0) const;
		PatchReport				  patchGround(const PatchEdits& edits);
		// Makes the changes here that `patched` has made to `base`, which it was forked from and this mesh comes from too. False
		// where both have changed the same thing, and then this mesh is of no more use. For a new fork of the last one finished,
		// before its own finish. It doesn't see a wall near what the other has only measured: patches have to be further apart than
		// both their widths reach.
		bool takeOver(const KindMesh& base, const KindMesh& patched);
		void finish(const PatchReport& report, KindWorkspace& scratch);

		const ShareWriter& shares() const { return *writer; }
		// By array, the pages this version copied of `base`, which it was forked from.
		std::map<std::string, CopiedPages> copiedSince(const KindMesh& base) const;

		// Triangle and vertex ids are stable: a patch reuses those it frees, and leaves the rest as they were. Triangles run
		// counter-clockwise seen from above. A patch leaves their corridor widths to refreshWidths.
		using PlacePages = SharedVector<Place, 128>;
		const PlacePages&	 vertices() const { return places; }
		const TrianglePages& triangles() const { return tris; }
		bool				 triangleLive(std::int32_t triangle) const { return live[index(triangle)] != 0; }
		std::int32_t		 liveTriangleCount() const { return liveTriangles; }
		// Vertices, and ids that no vertex has now. With areas, ids have gaps, so vertices() is longer.
		std::int64_t vertexSlots() const;

		// The outline edges a triangle's edge lies on, ascending; none for an edge that isn't fixed. An outline's edge where
		// ground runs on across it is not among them.
		std::vector<nav::EdgeSource> edgeSources(std::int32_t triangle, int edge) const;

		// The blocked outlines a triangle is inside, ascending, after kGroundToken.
		const std::vector<nav::RingId>& cover(std::int32_t triangle) const { return covers[index(coverIds[index(triangle)])].rings; }

		// What a triangle would be tagged if the blocked outlines over it that `isLeftOut` names weren't there.
		nav::FaceTags tagsWithout(std::int32_t triangle, const std::function<bool(nav::RingId)>& isLeftOut) const;

		const NavOutline& outline(nav::RingId ring) const { return outlineAt(ring).drawn; }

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
		const KindLabels& components() const { return labels; }
		// Of detailed ground alone.
		const KindLabels& detailedComponents() const { return hasSparseGround ? detailedLabels : labels; }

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

			bool operator==(const Line&) const = default;
		};

		// A piece of the cut, in the mesh or not.
		struct Link {
			Place						from; // the lesser of its two
			Place						to;
			std::vector<LinkSource>		sources; // by line id
			bool						groundLeft = false;
			bool						groundRight = false;
			bool						detailedLeft = false;
			bool						detailedRight = false;
			bool						fixed = false;	   // an edge of the mesh
			std::array<std::int32_t, 2> halfEdges{-1, -1}; // the triangle edges on its left and right, as triangle * 3 + edge

			bool operator==(const Link&) const = default;
		};

		struct Cover {
			std::vector<nav::RingId> rings;
			nav::FaceTags			 tags;
		};

		struct DoorBook {
			std::vector<std::optional<DoorPortal>>						doors;
			std::vector<nav::DoorId>									freeDoors;
			std::map<std::pair<Place, Place>, std::vector<nav::DoorId>> at; // ascending ids, by the ends of an edge
		};

		enum class IdOf : std::uint8_t { Outline, Line, Link, Place, Triangle, Cover };
		static constexpr std::size_t kIdKinds = 6;

		KindMesh(const KindMesh& other, bool isDeep, std::int32_t area, std::shared_ptr<KindWorkspace> workspace);

		static std::vector<SharedFreeIds> newIds(ShareWriter& writer, const KindMeshArgs& args);
		static std::vector<SharedFreeIds> carriedIds(const std::vector<SharedFreeIds>& others, const Carry& carry);

		SharedFreeIds& idsOf(IdOf kind) { return freeIds[index(area) * kIdKinds + static_cast<std::size_t>(kind)]; }
		std::int32_t   takeId(IdOf kind) { return idsOf(kind).take(); }
		void		   giveBack(IdOf kind, std::int32_t id) { idsOf(kind).giveBack(id); }
		// Of the pages this version has made, whose vectors may have grown since.
		void recountBytes();

		void growTriangles(std::size_t size);
		void growPlaces(std::size_t size);
		void growWorkspace() { workspace->growTo(tris.size(), places.size(), links.size()); }

		const Outline& outlineAt(nav::RingId ring) const { return *outlines[index(ring)]; }
		Outline&	   writeOutline(nav::RingId ring) { return outlines.write(index(ring)).write(*writer); }

		using LinkEnds = std::pair<Place, Place>;
		static std::uint32_t keyOfEnds(const LinkEnds& ends) { return keyOf(ends.first, ends.second); }
		static std::uint32_t keyOfRings(const std::vector<nav::RingId>& rings);
		static std::uint32_t keyOfGroup(std::int64_t tag) { return mixedKey(static_cast<std::uint64_t>(tag), 0, 0); }

		static std::size_t index(std::int32_t id) { return static_cast<std::size_t>(id); }
		static int		   next3(int at) { return at == 2 ? 0 : at + 1; }

		bool blocked(const LinkSource& source) const {
			return outlineAt(lines[index(static_cast<std::int32_t>(source.line))].ring).drawn.blocked;
		}
		bool		isDetailedGround(nav::RingId ring) const { return isDetailedGround(outlineAt(ring).drawn); }
		static bool isDetailedGround(const NavOutline& outline) { return !outline.blocked && outline.provenanceId != kSparseGround; }
		// Whether a source makes its link an edge of the mesh.
		bool makesEdge(const Link& link, const LinkSource& source) const {
			return link.groundLeft != link.groundRight || blocked(source) ||
				   (link.detailedLeft != link.detailedRight && isDetailedGround(lines[index(static_cast<std::int32_t>(source.line))].ring));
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
		bool	 belongs(const Link& link) const;
		SpaceBox triangleBox(std::int32_t triangle) const;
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

		LabelledGround ground(bool detailedOnly) const;
		// The end of a patch but for the labels: what it changed is in `report`.
		void settle(const PatchReport& report);
		void updateLabels(const PatchReport& report, LabelScratch& scratch);

		// Of what takeOver does (KindMeshJoin.cpp).
		bool takeOverOutlines(const KindMesh& base, const KindMesh& patched);
		bool takeOverLinks(const KindMesh& base, const KindMesh& patched);
		bool takeOverPlaces(const KindMesh& base, const KindMesh& patched);
		bool takeOverTriangles(const KindMesh& base, const KindMesh& patched);
		bool takeOverCovers(const KindMesh& base, const KindMesh& patched);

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

		// Before all it keeps the memory of.
		std::unique_ptr<ShareWriter> writer;

		Planet		  planet;
		PatchableMesh empty;

		std::int32_t				   area = 0;
		std::vector<SharedFreeIds>	   freeIds;	  // by area, and in each by IdOf
		std::shared_ptr<KindWorkspace> workspace; // nothing in one that is finished

		SharedVector<SharedPage<Outline>, 64> outlines;
		SharedGrid							  outlineGrid;

		SharedVector<Line, 128> lines;
		SharedGrid				lineGrid;

		SharedVector<Link, 16> links;
		SharedIds			   linkAt; // by keyOfEnds

		PlacePages						places;
		SharedVector<std::int32_t, 256> placeUses;	  // corners of live triangles
		SharedVector<std::int32_t, 256> fixedLinksAt; // how many end there
		SharedIds						placeAt;

		TrianglePages								  tris;
		SharedVector<std::array<std::int32_t, 3>, 64> edgeLinks; // -1 for an edge that isn't fixed
		SharedVector<std::int32_t, 256>				  coverIds;	 // -1 for a triangle that isn't live
		std::int32_t								  liveTriangles = 0;
		SharedGrid									  triangleGrid;

		SharedVector<Cover, 16>			covers;
		SharedVector<std::int32_t, 128> coverUses; // 0 for one that was let go
		SharedIds						coverAt;   // by keyOfRings

		std::uint64_t patchEpoch = nav::nextMeshGeneration();

		// What routes, widths, and labels need.
		std::int64_t maxClearance;
		bool		 hasSparseGround;
		FlagPages	 live;		   // 1 for a live triangle, by id
		FlagPages	 detailedLive; // 1 for a live one of detailed ground
		KindLabels	 labels;
		KindLabels	 detailedLabels;

		SharedIds groupOutlines; // the outline carrying each blocker group, by keyOfGroup

		SharedPage<DoorBook> doorBook;

		std::vector<std::int32_t> freshWidthTriangles; // made since refreshWidths
	};

	// The mesh as path queries and width searches read it, good until the next patch; resolved() is good now.
	struct KindView {
		using Point = Place;

		LabelledGround	  ground;
		FlagPages::Reader detailed;
		const KindMesh*	  mesh = nullptr;

		const nav::NavTriangle& triangle(std::int32_t id) const { return ground.triangle(id); }
		bool					isLive(std::int32_t id) const { return ground.isLive(id); }
		std::int32_t			triangleSlots() const { return ground.slots; }
		bool					isDetailed(std::int32_t id) const { return detailed[static_cast<std::size_t>(id)] != 0; }

		const Place&					 vertex(std::uint32_t id) const { return mesh->vertices()[id]; }
		KindView						 resolved() const { return mesh->view(); }
		std::int32_t					 locate(const Place& place) const { return mesh->locate(place); }
		const KindLabels*				 components() const { return &mesh->components(); }
		bool							 widthsCurrent() const { return mesh->widthsCurrent(); }
		std::uint64_t					 epoch() const { return mesh->epoch(); }
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const { return mesh->blockerGroup(tag); }
	};

} // namespace geometry::globe
