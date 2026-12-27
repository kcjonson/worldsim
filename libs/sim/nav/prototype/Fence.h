#pragma once

#include <globe/PatchableMesh.h>
#include <globe/SpaceGrid.h>

#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

// The edge between detailed and sparse ground, for a mesh that can't keep one. PatchableMesh joins all ground into one and
// has no mark for a kind of ground, so along the outside of the detailed ground, where there is sparse ground beyond, lies a
// strip kFenceMeters wide of a wall that nobody's belief but the colonists' holds. It is a stand-in: what it costs is the
// price of not having that edge in the mesh, and is counted apart.

namespace prototype {

	// Under every blocker group's range, and no wall's id in a play.
	inline constexpr std::int64_t kFenceBlocker = (std::int64_t{1} << 59) + 1;
	inline constexpr double		  kFenceMeters = 0.1;
	// How far it lies over the detailed ground. A strip that only touched the edge would cross the line of the ground there,
	// which is the same but for rounding, a millimetre from a corner. That makes a second corner with no wall at it, and a
	// search keeps no distance from one like that. Less than this leaves some of them; mesh-prototype --fence-check counts.
	inline constexpr double kFenceOverlapMeters = 0.005;

	class Fence {
	  public:
		// One that isn't raised knows the detailed ground, and puts up nothing.
		Fence(const geometry::globe::Planet& planet, bool isRaised);

		// Detailed ground and nothing else: where it ends, and what is on it.
		const geometry::globe::PatchableMesh& detailed() const { return ground; }

		void addGround(const std::vector<geometry::globe::NavOutline>& discs);
		void addChunk(std::int32_t chunk, const std::vector<geometry::globe::Place>& border);
		void dropChunk(std::int32_t chunk);

		// What the fence needs since the last call, on the end of `edits`, and the ids of what that put in.
		void gather(geometry::globe::PatchEdits& edits);
		void landed(std::span<const geometry::nav::RingId> added);

		std::size_t pieces() const { return posts.size(); }

		// All of it as it stands.
		std::vector<geometry::globe::NavOutline> outlines() const;

	  private:
		using Ends = std::pair<geometry::globe::Place, geometry::globe::Place>;
		struct Post {
			Ends						ends;
			geometry::globe::NavOutline outline;
			geometry::nav::RingId		ring = geometry::nav::kNoRing;
		};

		struct Side {
			geometry::globe::Place inner;
			geometry::globe::Place outer;
		};
		Side sideAt(const geometry::globe::Place& corner, const geometry::globe::Place& before, const geometry::globe::Place& after) const;
		std::optional<geometry::globe::NavOutline> outlineAt(const geometry::globe::Segment& edge) const;
		bool									   isWanted(const geometry::globe::SpaceBox& box) const;

		geometry::globe::Planet							  planet;
		bool											  isRaised;
		geometry::globe::PatchableMesh					  ground;
		std::map<std::int32_t, geometry::globe::SpaceBox> active;
		std::vector<geometry::globe::SpaceBox>			  changed;

		std::unordered_map<std::int32_t, Post> posts;
		std::map<Ends, std::int32_t>		   postAt;
		geometry::globe::SpaceGrid			   postGrid;
		std::vector<std::int32_t>			   freeIds;
		std::int32_t						   nextId = 0;
		std::vector<std::int32_t>			   coming;
	};

} // namespace prototype
