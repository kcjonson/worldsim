#pragma once

#include "../core/Vec2i64.h"
#include "../nav/SightCover.h"
#include "../nav/SightFrontier.h"
#include "../polygon/Polygon.h"
#include "../visibility/SightSkirt.h"
#include "Frame.h"
#include "PatchableMesh.h"
#include "Place.h"
#include "SeenOutline.h"
#include "SpaceGrid.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

// Everything the colonists have seen, for the whole planet: a mesh of the shapes they saw, which only grows
// (docs/technical/world-coordinates.md section 6).
//
// A look is worked out by the flat code in visibility/, in whole millimetres in the frame at the eye, so that is how a shape
// comes in. What is kept is places.

namespace geometry::globe {

	// Ground seen from a place, or on the way from it. The flat code finds the place at zero.
	struct SeenShape {
		// `outline` runs counter-clockwise by the flat tests, crosses itself nowhere, and goes once round zero (simpleAround).
		SeenShape(const Planet& planet, const Frame& frame, Ring outline);

		bool holds(const Place& place) const;

		Frame	 frame;
		Ring	 outline;
		SpaceBox box;
		bool	 isConvex;
	};

	// A ring in one frame as it is in another. A leg grows by the rims round each spot on it, and each is made in the frame
	// at its own spot, because near a pole north there and at the leg's start are different ways.
	Ring carried(const Frame& from, const Frame& to, std::span<const Vec2i64> ring);

	// The edge of the seen ground near an eye, as last read. A look is tested, straightened, and cut from the same eye, often
	// with nothing put in between, and reading the edge is most of the work.
	struct SeenEdgesRead {
		std::optional<Place>					 eye;
		std::uint64_t							 epoch = 0; // the mesh's
		Vec2i64									 low;
		Vec2i64									 high;
		std::vector<std::pair<Vec2i64, Vec2i64>> edges;
	};

	// The seen ground as sightShapeCovered and sightShapeFrontier read it, in the frame of the shape they are asked about.
	class SeenGroundInFrame {
	  public:
		SeenGroundInFrame(const PatchableMesh& mesh, const Frame& frame, SeenEdgesRead& read)
			: mesh(mesh),
			  frame(frame),
			  read(read) {}

		std::int32_t locate(const Vec2i64& point) const { return mesh.locate(frame.toPlace(point)); }
		bool		 groundCovers(const Ring& outline) const;
		// Those whose own flat box meets the one asked for: a box in space holds about a third more.
		void meshEdgesNear(
			const Vec2i64&							  low,
			const Vec2i64&							  high,
			std::vector<std::int32_t>&				  scratch,
			std::vector<std::pair<Vec2i64, Vec2i64>>& out
		) const;

	  private:
		const PatchableMesh& mesh;
		const Frame&		 frame;
		SeenEdgesRead&		 read;
	};

	class SeenGround {
	  public:
		explicit SeenGround(const Planet& planet);

		// Whether a shape would add nothing worth having. An edge moves by a few millimetres on its way into the mesh, so now
		// and then a shape that is all there is found to add a strip, which does no harm.
		bool covers(const SeenShape& shape);
		// What a look is grown by (skirtedSightShape) before frontier: less than on flat ground, by what frontier can move it.
		static constexpr std::int64_t kSkirtMillimeters = kSeenSkirtMm - kStraightenMillimeters - kPushMillimeters;

		// What a shape would add, as pieces in its frame that overlap what is there. Its outline is straightened first.
		nav::SightFrontier frontier(const SeenShape& shape, std::vector<Ring>& pieces);
		// One patch. In another order the pieces make the same ground, but for a millimetre or two along its edge.
		PatchReport add(const Frame& frame, std::span<const Ring> pieces);

		// Whether a place has been seen, going by what is in the mesh.
		bool holds(const Place& place) const { return ground.locate(place) >= 0; }

		// The rest also take the shapes that are still waiting to go in, and answer for both together.
		using Waiting = std::span<const SeenShape* const>;

		bool isSeen(const Place& place, Waiting waiting) const;
		// The whole of an outline. It can be a strip of PatchableMesh::kCoverSlackMillimeters short, and a gap up to
		// 5 mm wide can count as seen: that is how near seen ground is known. `edgesRead` adds up the edges of the seen ground it
		// read.
		bool isSeen(std::span<const Place> outline, Waiting waiting, std::int64_t* edgesRead = nullptr) const;
		// The seen place nearest `to` on the line from `from` to it, or none when nothing on the line has been seen.
		// `edgesRead` adds up the edges of the seen ground it read.
		std::optional<Place> lastSeenToward(const Place& from, const Place& to, Waiting waiting, std::int64_t* edgesRead = nullptr) const;

		// Boxes that hold all the seen ground near `box`, and some that isn't seen: at most one for each kCellMillimeters of
		// space, and one for each shape waiting. For finding out cheaply that there is nothing to draw.
		static constexpr std::int64_t kCellMillimeters = 64'000;
		void						  appendSeenBoxes(const SpaceBox& box, Waiting waiting, std::vector<SpaceBox>& out) const;
		bool						  anySeenBox(const SpaceBox& box, Waiting waiting) const;

		// The triangles, the edge of what has been seen, and a number that moves whenever they do.
		const PatchableMesh& mesh() const { return ground; }
		double				 squareMeters() const;

	  private:
		// Calls `visit` with each box appendSeenBoxes gives, until it returns true, and returns whether it did.
		template <typename Visit>
		bool anyBox(const SpaceBox& box, Waiting waiting, const Visit& visit) const;

		Planet		  planet;
		PatchableMesh ground;

		// What is seen in a cell; the key is the cell's number on each axis. Only cells the ground passes through.
		std::unordered_map<Place, SpaceBox> seenIn;
		std::optional<SpaceBox>				seenAll; // round all of it

		nav::SightCoverScratch	  coverScratch;
		nav::SightFrontierScratch frontierScratch;
		std::vector<Vec2i64>	  cornerScratch;
		SeenEdgesRead			  edgesRead;
	};

} // namespace geometry::globe
