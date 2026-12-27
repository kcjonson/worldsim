#pragma once

#include "AskQueue.h"

#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <globe/PlainVector.h>
#include <globe/SpaceGrid.h>
#include <globe/Spots.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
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

		// Whether a disc can stand at a spot and touch nothing. Adds how much it looked at to `looked`, as all of these do.
		bool isClearAt(const geometry::globe::PlainVector3& spot, double radiusMillimeters, std::int64_t& looked) const;
		// Whether it can go along a way. `ends` are where its walker is and wants to be: where one stands nearer to a solid than the
		// radius, he may be that near to it within his width of that end.
		bool isClear(
			std::span<const geometry::globe::PlainVector3>		way,
			const std::array<geometry::globe::PlainVector3, 2>& ends,
			double												radiusMillimeters,
			std::int64_t&										looked
		) const;

		// The spot of any solid's edge that is nearest, if one is nearer than `reach`.
		std::optional<geometry::globe::PlainVector3>
		nearestWithin(const geometry::globe::PlainVector3& spot, double reach, std::int64_t& looked) const;

		// Whether a spot is inside something solid.
		bool holds(const geometry::globe::PlainVector3& spot) const;

		struct Kept {
			const std::vector<geometry::globe::PlainVector3>* corners;
			geometry::globe::SpaceBox						   box;
		};
		std::optional<Kept> find(OutlineId id) const;

		// Calls `visit(id, corners, box)` with each solid whose box meets this one, by its slot.
		template <typename Visit>
		void eachNear(const geometry::globe::SpaceBox& box, const Visit& visit) const {
			for (const std::int32_t slot : grid.idsIn(box)) {
				const Solid& solid = solids[static_cast<std::size_t>(slot)];
				visit(solid.id, solid.corners, grid.boxOf(slot));
			}
		}

		// In no order to rely on, for the checks.
		std::vector<const geometry::globe::NavOutline*> all() const;

	  private:
		// Whether `isTooNear` says so of the corners of a solid near a line.
		template <typename IsTooNear>
		bool isAnyNear(const geometry::globe::SpotLine& line, double reach, std::int64_t& looked, const IsTooNear& isTooNear) const;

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
	geometry::globe::PlainVector3 nearestOn(const geometry::globe::SpotLine& line, const geometry::globe::PlainVector3& spot);

} // namespace prototype
