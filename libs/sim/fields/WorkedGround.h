#pragma once

// The ground colonists have worked (docs/technical/ground-state-and-strips.md): exact shapes, which stay when a field is
// removed or its rows are turned. It knows nothing of fields. The strips being worked now are here too (Stretch), until
// their ground is joined to the rest.

#include "FieldConfig.h"
#include "Plantings.h"
#include "RowAxes.h"
#include "StripKey.h"

#include <core/BoxTree.h>
#include <ecs/EntityID.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace fields {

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

	enum class GroundState : std::uint8_t {
		Tilled,
		Sown,
		Worked, // what stood in it was cut, or died back
	};

	struct GroundUse {
		GroundState state = GroundState::Tilled;
		PlantingId	planting = kInvalidPlanting; // what stands in Sown ground, and none in any other

		bool operator==(const GroundUse&) const = default;
	};

	/// Ground of one use, kept in the axes of the field it was worked in. Its polygons share no ground by more than rounding,
	/// with each other or with another patch's.
	struct GroundPatch {
		RowAxes								 rows;
		GroundUse							 use;
		std::vector<geometry::RegionPolygon> ground;	   // none once all of it has moved on
		std::uint64_t						 revision = 0; // moves with every change of `ground`
	};

	/// One open length of a strip, with somebody at work on it or not yet joined to the patch it will be part of.
	struct Stretch {
		StripKey				strip;
		StripSize				size; // of the strips it was cut among
		ecs::EntityID			worker = ecs::kInvalidEntity;
		RowAxes					rows;
		geometry::RegionPolygon ground;	  // all that was open there when work began
		geometry::Ring			outline;  // the field's about the strip, as it was then
		std::int64_t			from = 0; // along the row
		std::int64_t			to = 0;	  // less than `from` when worked the other way
		/// Of the way to `to`. A tick's work can be under a millimetre, so the fraction is kept.
		double workedMm = 0.0;
		bool		  isEnded = false;			 // nobody works it any more
		std::uint32_t crop = 0;					 // what is sown or reaped; none for tilling
		double		  seedUnits = 0.0;			 // sowing alone: what is spent on it, the field's credit at the start with it
		double		  reapedSquareMeters = 0.0;	 // tilling alone: of its ground, what was Worked, which goes faster
		double		  unitsPerSquareMeter = 0.0; // reaping alone: what its planting gives now, or gave while it stood

		/// Where along the row work has come to.
		[[nodiscard]] std::int64_t reached() const;
		/// Of its ground, by the share of the way behind him.
		[[nodiscard]] double squareMetersDone() const;
		/// fields::middleAhead of it.
		[[nodiscard]] geometry::Vec2i64 middleAhead() const;
	};

	class WorkedGround {
	  public:
		/// In the order they were begun, no two of one use in the same axes. One left with no ground keeps its place and its rows:
		/// what was made from it, a mesh or a Joined not yet taken, is known by its place and is still in those rows.
		[[nodiscard]] const std::vector<GroundPatch>& patches() const { return records; }

		/// Makes ground that is neither Tilled nor Sown, in `rows`, Tilled. What of it was Worked no longer is, and what that leaves
		/// too small to work comes with it, as in a move. Here and in a move, holes too small to work are filled, whatever another
		/// use may have in one.
		void join(const RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground);

		/// Gives the use `to` to whatever under `ground`, in `rows`, has the use `from`, and leaves the rest of `ground` as it
		/// is. What moves is kept in `rows`, whichever axes it was in. What a patch is left with that is too small to work goes
		/// too, or it would stay behind for good. It cuts the whole patch, so it is for one update alone.
		void move(const RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground, const GroundUse& from, const GroundUse& to);

		/// All the ground `planting` still has becomes Worked, in the axes it is in. For one update alone, as a move is.
		void endPlanting(PlantingId planting);

		/// What `planting` still stands on; 0 once it has no ground left.
		[[nodiscard]] double squareMetersSown(PlantingId planting) const;

		/// In the order they were begun, no two on one strip.
		[[nodiscard]] const std::vector<Stretch>& stretches() const { return begun; }
		/// Null for none. Good until one is begun or joined.
		[[nodiscard]] const Stretch* stretchOn(const StripKey& strip) const;
		void						 begin(Stretch stretch);
		/// Moves `worker`'s work on a strip on by that much of its way, as far as its end. False when they have none there any
		/// more: it can be ended, and joined, between two ticks of it.
		[[nodiscard]] bool moveOn(ecs::EntityID worker, const StripKey& strip, double millimeters);
		/// Spends one more unit of seed on that strip, which has a stretch.
		void spendSeed(const StripKey& strip);
		/// What reaping that strip, which has a stretch, gives from now on.
		void setYield(const StripKey& strip, double unitsPerSquareMeter);
		/// The strip has a stretch.
		void end(const StripKey& strip);
		/// Gives `ground`, in the rows of `stretch`, the use that work on a crop makes of it (CropSystem::sow and reap).
		using WorkCrop = std::function<void(const Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground)>;
		/// Joins what was worked of the first stretch that is ended, and lets the stretch go. Its strip, or nothing when none is.
		/// `workCrop` is asked for one of sowing or reaping, with no ground when none was done.
		std::optional<StripKey> joinEnded(const WorkCrop& workCrop);

		struct Joined {
			std::size_t		  patch = 0; // among patches()
			geometry::TreeBox box;		 // in its rows
		};
		/// Each piece joined to a patch since this was last asked, new or moved from another. They are told once, so only one may ask:
		/// StripSystem.
		[[nodiscard]] std::vector<Joined> takeJoined() { return std::exchange(joins, {}); }

	  private:
		/// What was of that use under `ground`, and is now of none.
		std::vector<geometry::RegionPolygon>
			 take(const RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground, const GroundUse& use);
		void add(const RowAxes& rows, const GroundUse& use, const std::vector<geometry::RegionPolygon>& ground);

		std::vector<GroundPatch> records;
		std::vector<Stretch>	 begun;
		std::vector<Joined>		 joins; // not yet taken
	};

} // namespace fields
