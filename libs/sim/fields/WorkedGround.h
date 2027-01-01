#pragma once

// The ground colonists have worked (docs/technical/ground-state-and-strips.md): exact shapes, which stay when a field is
// removed or its rows are turned. It knows nothing of fields. The strips being worked now are here too (Stretch), until
// their ground is joined to the rest.

#include "RowAxes.h"
#include "StripKey.h"

#include <core/BoxTree.h>
#include <ecs/EntityID.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace fields {

	struct StripSize;

	/// The least length of work along a row, and the least width ground is worked at.
	inline constexpr std::int64_t kLeastWorkedMm = 20;

	/// Whether ground counts as done as it is: narrower than kLeastWorkedMm on average, or under a hundredth of a square
	/// metre. The rounding between two pieces of work leaves such ground, and nobody is sent to it.
	[[nodiscard]] bool tooSmallToWork(const geometry::RegionRings& ground);

	/// Drops the corners rounding left on slanted edges, which are within a millimetre of the edge without them. The ends of an
	/// edge along the rows or across them stay: the work beside it is cut on the same line, and an end moved off that line
	/// would leave a slit as long as the edge. What has no width left goes.
	void simplifyWorked(std::vector<geometry::RegionPolygon>& ground);

	[[nodiscard]] geometry::TreeBox boxOf(const geometry::Ring& ring);

	/// The middle, across the rows, of the widest piece of `ground` that work from `from` to `to` comes to next, `workedMm` of
	/// its way done.
	[[nodiscard]] geometry::Vec2i64
	middleAhead(const geometry::RegionPolygon& ground, std::int64_t from, std::int64_t to, double workedMm);

	/// Ground worked in one field's axes. Its polygons share no ground by more than rounding, with each other or with
	/// another patch's.
	struct GroundPatch {
		RowAxes								 rows;
		std::vector<geometry::RegionPolygon> ground;
		std::uint64_t						 revision = 0; // moves with every join
	};

	/// One open length of a strip, with somebody at work on it or not yet joined to the patch it will be part of.
	struct Stretch {
		StripKey				strip;
		ecs::EntityID			worker = ecs::kInvalidEntity;
		RowAxes					rows;
		geometry::RegionPolygon ground;	  // all that was open there when work began
		geometry::Ring			outline;  // the field's about the strip, as it was then
		std::int64_t			from = 0; // along the row
		std::int64_t			to = 0;	  // less than `from` when worked the other way
		/// Of the way to `to`. A tick's work can be under a millimetre, so the fraction is kept.
		double workedMm = 0.0;
		bool   isEnded = false; // nobody works it any more

		/// Where along the row work has come to.
		[[nodiscard]] std::int64_t reached() const;
		/// fields::middleAhead of it.
		[[nodiscard]] geometry::Vec2i64 middleAhead() const;
	};

	class WorkedGround {
	  public:
		/// In the order they were begun.
		[[nodiscard]] const std::vector<GroundPatch>& patches() const { return records; }

		/// Adds `ground`, in `rows`, to the patch with those axes, or begins one. Fills the holes too small to work.
		void join(const RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground);

		/// In the order they were begun, no two on one strip.
		[[nodiscard]] const std::vector<Stretch>& stretches() const { return begun; }
		/// Null for none. Good until one is begun or joined.
		[[nodiscard]] const Stretch* stretchOn(const StripKey& strip) const;
		void						 begin(Stretch stretch);
		/// Moves `worker`'s work on a strip on by that much of its way, as far as its end. False when they have none there any
		/// more: it can be ended, and joined, between two ticks of it.
		[[nodiscard]] bool moveOn(ecs::EntityID worker, const StripKey& strip, double millimeters);
		/// The strip has a stretch.
		void end(const StripKey& strip);
		/// Joins what was worked of the first stretch that is ended, and lets the stretch go. Its strip, or nothing when none is.
		std::optional<StripKey> joinEnded(const StripSize& size);

		struct Joined {
			std::size_t		  patch = 0; // among patches()
			geometry::TreeBox box;		 // in its rows
		};
		/// Each piece joined since this was last asked. They are told once, so only one may ask: StripSystem.
		[[nodiscard]] std::vector<Joined> takeJoined() { return std::exchange(joins, {}); }

	  private:
		std::vector<GroundPatch> records;
		std::vector<Stretch>	 begun;
		std::vector<Joined>		 joins; // not yet taken
	};

} // namespace fields
