#pragma once

#include "AskQueue.h"

#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <globe/PlainVector.h>
#include <globe/SpaceGrid.h>
#include <globe/Spots.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

// Everything solid the detailed mesh was given but water, whether or not it stands on its ground: what a way over the sparse
// mesh, which knows of none of it, has to keep clear of. Water is left out because sparse ground has its own.

namespace prototype {

	class Solids {
	  public:
		explicit Solids(const geometry::globe::Planet& planet)
			: planet(planet) {}

		// Of a patch of the detailed ground. What it points at has to live as long as this does. Adds a box round each solid that
		// came or went to `changed`.
		void apply(const Batch& batch, std::vector<geometry::globe::SpaceBox>& changed);

		// Whether a disc can go along a way and touch nothing. Where one end of the way stands nearer to an edge than the radius, it
		// may be that near to it all along. Adds how much it looked at to `looked`.
		bool isClear(std::span<const geometry::globe::PlainVector3> way, double radiusMillimeters, std::int64_t& looked) const;

		// Whether a spot is inside something solid.
		bool holds(const geometry::globe::PlainVector3& spot) const;

		std::size_t count() const { return slotOf.size(); }

		// Calls `visit(id, corners, box)` with each solid whose box meets this one, by its slot.
		template <typename Visit>
		void eachNear(const geometry::globe::SpaceBox& box, const Visit& visit) const {
			for (const std::int32_t slot : grid.idsIn(box)) {
				const Solid& solid = solids[static_cast<std::size_t>(slot)];
				visit(solid.id, solid.corners, grid.boxOf(slot));
			}
		}

		// The outlines whose boxes meet one, by looking at every one of them and not in the grid, which is for the checks.
		std::vector<const geometry::globe::NavOutline*> allNear(const geometry::globe::SpaceBox& box) const;

		// In no order to rely on, for the checks.
		std::vector<const geometry::globe::NavOutline*> all() const;

	  private:
		struct Solid {
			OutlineId								   id = 0;
			const geometry::globe::NavOutline*		   outline = nullptr;
			std::vector<geometry::globe::PlainVector3> corners;
		};

		static bool isSolid(const geometry::globe::NavOutline& outline);

		geometry::globe::Planet						planet;
		std::vector<Solid>							solids;
		std::vector<std::int32_t>					freeSlots;
		std::unordered_map<OutlineId, std::int32_t> slotOf;
		geometry::globe::SpaceGrid					grid;
	};

	// How near two lines on the ground come to each other, in millimetres. Nothing where they cross.
	double distanceBetween(const geometry::globe::SpotLine& one, const geometry::globe::SpotLine& other);

} // namespace prototype
