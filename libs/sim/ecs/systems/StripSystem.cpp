#include "StripSystem.h"

#include "AIDecisionSystem.h"
#include "ChainClaims.h"
#include "CropSystem.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"
#include "WeatherSystem.h"

#include "../EntityPosition.h"
#include "../Goods.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"

#include <assets/AssetRegistry.h>
#include <core/IntegerDivision.h>
#include <fields/FieldStore.h>
#include <fields/StandLayout.h>
#include <fields/WorkedGround.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <utility>
#include <variant>

namespace ecs {

	using fields::StripKey;
	using fields::StripWork;
	using geometry::Vec2i64;

	namespace {

		// The clearing's round reads one an update, so this falls behind only when rows are turned.
		constexpr std::size_t kTilesReadPerUpdate = 4;

		// Of those to sow: how many are asked an update whether they wait for tilling, and how many put on offer or taken back,
		// each of which costs more the more strips the field has.
		constexpr std::size_t kStripsSortedPerUpdate = 200;
		constexpr std::size_t kStripsMovedPerUpdate = 8;

		constexpr double kSquareMillimetersPerSquareMeter = 1.0e6;

		constexpr std::array kWorks{StripWork::Till, StripWork::Sow, StripWork::Reap};
		constexpr std::array kGroundWorks{StripWork::Till, StripWork::Sow}; // those held up by what lies on the ground

		geometry::Ring ringOf(const geometry::TreeBox& box) {
			const Vec2i64 low{static_cast<std::int64_t>(box.lowX), static_cast<std::int64_t>(box.lowY)};
			const Vec2i64 high{static_cast<std::int64_t>(box.highX), static_cast<std::int64_t>(box.highY)};
			return {low, {high.x, low.y}, high, {low.x, high.y}};
		}

		Vec2i64 lowCornerOf(const StripKey& key, std::int32_t halfMetre, const fields::StripSize& size) {
			return {key.segment * size.lengthMm + halfMetre * fields::kHalfMetreMm, key.band * size.widthMm};
		}

		/// The corners of that half metre of a strip, as wide as the strip.
		world::PointRing cornersOf(const fields::RowAxes& rows, const StripKey& key, std::int32_t halfMetre, const fields::StripSize& size) {
			const Vec2i64 low = lowCornerOf(key, halfMetre, size);
			const Vec2i64 high = low + Vec2i64{fields::kHalfMetreMm, size.widthMm};
			return {
				fields::placeOf(rows, low),
				fields::placeOf(rows, {high.x, low.y}),
				fields::placeOf(rows, high),
				fields::placeOf(rows, {low.x, high.y}),
			};
		}

		std::vector<fields::ClosedStrip>
		closedBy(const GroundTaken& taken, EntityID field, const fields::RowAxes& rows, const fields::StripSize& size, StripWork work) {
			const geometry::Ring outline = fields::inRows(rows, taken.outline.empty() ? world::PointRing{taken.position} : taken.outline);
			return fields::closedBy(field, rows.rowMillidegrees, size, outline, work);
		}

		geometry::TreeBox widened(const geometry::TreeBox& box, const fields::StripSize& size) {
			const auto along = static_cast<double>(size.lengthMm);
			const auto across = static_cast<double>(size.widthMm);
			return {.lowX = box.lowX - along, .lowY = box.lowY - across, .highX = box.highX + along, .highY = box.highY + across};
		}

		bool liesOver(const geometry::TreeBox& box, const StripKey& key, const fields::StripSize& size) {
			const auto startX = static_cast<double>(key.segment * size.lengthMm);
			const auto startY = static_cast<double>(key.band * size.widthMm);
			return box.lowX < startX + static_cast<double>(size.lengthMm) && box.highX > startX &&
				   box.lowY < startY + static_cast<double>(size.widthMm) && box.highY > startY;
		}

		/// Strips told of more than once made one, in key order.
		void mergeByKey(std::vector<fields::ClosedStrip>& closed) {
			std::ranges::sort(closed, {}, &fields::ClosedStrip::key);
			std::size_t kept = 0;
			for (const fields::ClosedStrip& each : closed) {
				if (kept > 0 && closed[kept - 1].key == each.key) {
					closed[kept - 1].halfMetres |= each.halfMetres;
				} else {
					closed[kept++] = each;
				}
			}
			closed.resize(kept);
		}

		struct Ends {
			Vec2i64 low;
			Vec2i64 high;
			double	lowSquareMeters = 0.0; // of the piece that ends there
			double	highSquareMeters = 0.0;
		};
		/// Where work on a piece of ground begins from either side, across the rows from where its worker stands.
		Ends endsOf(const geometry::RegionPolygon& piece) {
			const geometry::TreeBox box = fields::boxOf(piece.outer);
			const auto				low = std::llround(box.lowX);
			const auto				high = std::llround(box.highX);
			const double			squareMeters = geometry::regionAreaSquareMeters(piece);
			return {
				.low = {low, fields::middleAhead(piece, low, high, 0.0).y},
				.high = {high, fields::middleAhead(piece, high, low, 0.0).y},
				.lowSquareMeters = squareMeters,
				.highSquareMeters = squareMeters,
			};
		}
		/// The two ends of all the pieces along the row.
		Ends endsOf(const std::vector<geometry::RegionPolygon>& ground) {
			Ends ends = endsOf(ground.front());
			for (const geometry::RegionPolygon& piece : ground) {
				const Ends own = endsOf(piece);
				if (own.low.x < ends.low.x) {
					ends.low = own.low;
					ends.lowSquareMeters = own.lowSquareMeters;
				}
				if (own.high.x > ends.high.x) {
					ends.high = own.high;
					ends.highSquareMeters = own.highSquareMeters;
				}
			}
			return ends;
		}

		/// A bit for each half metre, from the strip's start, that `ground` lies over.
		std::uint64_t
		halfMetresUnder(const std::vector<geometry::RegionPolygon>& ground, const StripKey& key, const fields::StripSize& size) {
			const std::int64_t start = key.segment * size.lengthMm;
			std::uint64_t	   halfMetres = 0;
			for (const geometry::RegionPolygon& piece : ground) {
				const geometry::TreeBox box = fields::boxOf(piece.outer);
				const std::int64_t		end = geometry::ceilDiv(std::llround(box.highX) - start, fields::kHalfMetreMm);
				for (std::int64_t each = geometry::floorDiv(std::llround(box.lowX) - start, fields::kHalfMetreMm); each < end; ++each) {
					halfMetres |= std::uint64_t{1} << static_cast<std::uint64_t>(each);
				}
			}
			return halfMetres;
		}

		/// Those, and all on either side as far as the nearest closed one.
		std::uint64_t upToClosed(std::uint64_t halfMetres, std::uint64_t closed) {
			while (true) {
				const std::uint64_t wider = (halfMetres | halfMetres << 1U | halfMetres >> 1U) & ~closed;
				if (wider == halfMetres) {
					return halfMetres;
				}
				halfMetres = wider;
			}
		}

		/// The strips for `work` that share ground with that one. Strips of every work are as long, and begin in the same places.
		std::vector<StripKey> stripsAcross(const fields::StripSizes& sizes, const StripKey& key, StripWork work) {
			const std::int64_t	  own = sizes.of(key.work).widthMm;
			const std::int64_t	  width = sizes.of(work).widthMm;
			const std::int64_t	  end = geometry::ceilDiv((key.band + 1) * own, width);
			std::vector<StripKey> strips;
			for (std::int64_t band = geometry::floorDiv(key.band * own, width); band < end; ++band) {
				StripKey each = key;
				each.band = static_cast<std::int32_t>(band);
				each.work = work;
				strips.push_back(each);
			}
			return strips;
		}

		std::int64_t squaredApart(const Vec2i64& first, const Vec2i64& second) {
			const Vec2i64 apart = second - first;
			return apart.x * apart.x + apart.y * apart.y;
		}

		double squareMetersOf(const std::vector<geometry::RegionPolygon>& ground) {
			double squareMeters = 0.0;
			for (const geometry::RegionPolygon& piece : ground) {
				squareMeters += std::abs(geometry::signedAreaSquareMeters(piece.outer));
				for (const geometry::Ring& hole : piece.holes) {
					squareMeters -= std::abs(geometry::signedAreaSquareMeters(hole));
				}
			}
			return squareMeters;
		}

		/// The square metres of a rim round `outline` as narrow as fields::tooSmallToWork has it.
		double narrowestRimOf(const geometry::Ring& outline) {
			double perimeterMm = 0.0;
			for (std::size_t corner = 0; corner < outline.size(); ++corner) {
				perimeterMm += std::sqrt(static_cast<double>(squaredApart(outline[corner], outline[(corner + 1) % outline.size()])));
			}
			return perimeterMm * static_cast<double>(fields::kLeastWorkedMm) / 2.0 / kSquareMillimetersPerSquareMeter;
		}

		std::vector<world::WorldPoint> sharedStorage(const World& world) {
			std::vector<world::WorldPoint> places;
			world.visitEach<StorageConfiguration>([&](EntityID container, const StorageConfiguration&) {
				if (isSharedStorage(world, container)) {
					places.push_back(world.getComponent<Location>(container)->point);
				}
				return true;
			});
			std::ranges::sort(places);
			return places;
		}

	} // namespace

	std::optional<StripWork> stripWorkOf(GoalType type) {
		return type == GoalType::Till	? std::optional(StripWork::Till)
			   : type == GoalType::Sow	? std::optional(StripWork::Sow)
			   : type == GoalType::Reap ? std::optional(StripWork::Reap)
										: std::nullopt;
	}

	void StripSystem::update(float /*deltaTime*/) {
		if (fieldStore == nullptr || worked == nullptr || !groundTaken) {
			return;
		}
		endStretches();
		dropLostFields();
		followCrops();
		followPlantings();
		lookAtStorage();
		// The cutter made for it is kept for whoever begins a strip after it.
		const bool isJoined = joinGround();
		if (!isJoined) {
			readTiles();
			lookAgain();
		}
		findRipe();
		if (!isJoined) {
			openNextPatch();
			cutNext();
			for (auto& [field, strips] : stripsOf) {
				if (queue.empty()) {
					strips.cutter.reset();
					std::ranges::for_each(strips.ripe, [](auto& each) { each.second.cutter.reset(); });
				}
				strips.isCutOnce =
					strips.isCutOnce || (!strips.tiles.empty() && !isAnyQueued(field) && std::ranges::all_of(strips.tiles, &Tile::isKnown));
			}
		}
		lookAtSeed();
		for (auto& [field, strips] : stripsOf) {
			for (const StripWork work : kWorks) {
				keepGoal(field, strips, work);
			}
		}
		lookAtGround();
	}

	std::span<const OpenStrip> StripSystem::openStrips(EntityID field, StripWork work) const {
		const auto found = stripsOf.find(field);
		return found != stripsOf.end() ? found->second.of(work).open.all() : std::span<const OpenStrip>{};
	}

	OpenStrips* StripSystem::stripsToChoose(EntityID field, StripWork work) {
		const auto found = stripsOf.find(field);
		return found != stripsOf.end() ? &found->second.of(work).open : nullptr;
	}

	const OpenStrip* StripSystem::find(const StripKey& key) const {
		const auto found = stripsOf.find(key.field);
		return found != stripsOf.end() ? found->second.of(key.work).open.find(key) : nullptr;
	}

	bool StripSystem::beginStretch(EntityID worker, const StripKey& key, const world::WorldPoint& from, std::uint32_t seedUnits) {
		if (const fields::Stretch* begun = worked->stretchOn(key)) {
			return begun->worker == worker && !begun->isEnded;
		}
		const auto found = stripsOf.find(key.field);
		const bool isHeldUp = key.work != StripWork::Reap && !isFieldClear(key.field);
		if (found == stripsOf.end() || isHeldUp || !found->second.isKnown(key) || isUnderEnded(found->second, key)) {
			return false;
		}
		FieldStrips&	   strips = found->second;
		const fields::RowAxes& rows = rowsOf(strips, key);
		const Vec2i64		   start = fields::inRows(rows, {from}).front();
		std::int64_t	   nearest = std::numeric_limits<std::int64_t>::max();
		fields::Stretch		   stretch{.strip = key, .size = strips.sizeOf(key), .worker = worker, .rows = rows};
		for (const geometry::RegionPolygon& piece : cut(strips, key)) {
			const Ends		   ends = endsOf(piece);
			const std::int64_t toLow = squaredApart(start, ends.low);
			const std::int64_t toHigh = squaredApart(start, ends.high);
			if (std::min(toLow, toHigh) < nearest) {
				nearest = std::min(toLow, toHigh);
				stretch.ground = piece;
				stretch.from = toLow <= toHigh ? ends.low.x : ends.high.x;
				stretch.to = toLow <= toHigh ? ends.high.x : ends.low.x;
			}
		}
		if (stretch.ground.outer.empty()) {
			return false;
		}
		const fields::StripCutter& cutter = cutterFor(strips, key);
		stretch.outline = cutter.outlineAbout(key);
		if (key.work == StripWork::Till) {
			stretch.reapedSquareMeters = cutter.squareMetersReaped(stretch.ground);
		}
		if (key.work == StripWork::Reap) {
			const auto&				 crops = world->getSystem<CropSystem>();
			const fields::PlantingId planting = worked->patches()[key.patch].use.planting;
			stretch.crop = crops.plantings().get(planting)->sowing.crop;
			stretch.unitsPerSquareMeter = crops.unitsPerSquareMeter(planting);
		}
		if (const std::optional<CropSeed> seed = key.work == StripWork::Sow ? seedOf(strips.crop) : std::nullopt; seed.has_value()) {
			SeedCredit&	 credit = credits.try_emplace(key.field, SeedCredit{.crop = strips.crop}).first->second;
			const double freeUnits = creditFor(worker, key.field);
			const double lacking = geometry::regionAreaSquareMeters(stretch.ground) * seed->unitsPerSquareMeter - seedUnits;
			stretch.crop = strips.crop;
			stretch.seedUnits = std::clamp(lacking, std::min(freeUnits, 0.0), std::max(freeUnits, 0.0));
			credit.units -= stretch.seedUnits;
		}
		worked->begin(std::move(stretch));
		return true;
	}

	const fields::Stretch* StripSystem::stretchOf(EntityID worker, const StripKey& key) const {
		const fields::Stretch* stretch = worked != nullptr ? worked->stretchOn(key) : nullptr;
		return stretch != nullptr && stretch->worker == worker && !stretch->isEnded ? stretch : nullptr;
	}

	std::optional<world::WorldPoint> StripSystem::placeReached(EntityID worker, const StripKey& key) const {
		const fields::Stretch* stretch = stretchOf(worker, key);
		return stretch != nullptr ? std::optional(fields::placeOf(stretch->rows, stretch->middleAhead())) : std::nullopt;
	}

	bool StripSystem::moveOn(EntityID worker, const StripKey& key, double millimeters) {
		return worked->moveOn(worker, key, millimeters);
	}

	void StripSystem::spendSeed(const StripKey& key) {
		worked->spendSeed(key);
	}

	geometry::TreeBox StripSystem::halfMetreBox(const fields::Stretch& stretch, std::int32_t halfMetre) {
		const Vec2i64 low = lowCornerOf(stretch.strip, halfMetre, stretch.size);
		return {
			.lowX = static_cast<double>(low.x),
			.lowY = static_cast<double>(low.y),
			.highX = static_cast<double>(low.x + fields::kHalfMetreMm),
			.highY = static_cast<double>(low.y + stretch.size.widthMm)
		};
	}

	bool StripSystem::enterHalfMetre(const fields::Stretch& stretch, std::int32_t halfMetre) {
		if (stretch.strip.work == StripWork::Reap) {
			return true;
		}
		if (isTakenNow(stretch.rows, stretch.strip, stretch.size, halfMetre)) {
			foundInTheWay.push_back({.strip = stretch.strip, .halfMetre = halfMetre});
			return false;
		}
		if (turnUnder) {
			const std::int64_t low = lowCornerOf(stretch.strip, halfMetre, stretch.size).x;
			turnUnder(cornersOf(stretch.rows, stretch.strip, halfMetre, stretch.size), [&](const world::WorldPoint& place) {
				const Vec2i64 point = fields::inRows(stretch.rows, {place}).front();
				const auto	  isIn = [&point](const geometry::Ring& ring) {
					   return geometry::pointInPolygon(point, ring) != geometry::PointInPolygon::Outside;
				};
				return point.x >= low && point.x <= low + fields::kHalfMetreMm && isIn(stretch.ground.outer) &&
					   std::ranges::none_of(stretch.ground.holes, isIn);
			});
		}
		return true;
	}

	bool StripSystem::isTakenNow(
		const fields::RowAxes& rows, const StripKey& key, const fields::StripSize& size, std::int32_t halfMetre
	) const {
		if (!takenNow) {
			return false;
		}
		return std::ranges::any_of(takenNow(key.field, cornersOf(rows, key, halfMetre, size)), [&](const GroundTaken& taken) {
			const std::vector<fields::ClosedStrip> closed = closedBy(taken, key.field, rows, size, key.work);
			const auto							   own = std::ranges::find(closed, key, &fields::ClosedStrip::key);
			return own != closed.end() && ((own->halfMetres >> halfMetre) & 1U) != 0;
		});
	}

	std::optional<int> StripSystem::percentWorked(EntityID field) const {
		const auto found = stripsOf.find(field);
		if (found == stripsOf.end() || !found->second.isCutOnce) {
			return std::nullopt;
		}
		const fields::Field* drawn = fieldOf(field);
		if (drawn == nullptr) {
			return std::nullopt;
		}
		const FieldStrips& strips = found->second;
		const double	   whole = std::abs(geometry::signedAreaSquareMeters(drawn->ring));
		const double	   done = squareMetersWorked(*drawn, strips, squareMetersUnderWay());
		const auto		   percent = static_cast<int>(std::floor(100.0 * done / whole));
		return std::clamp(percent, 0, strips.unworked.squareMillimeters.empty() ? 100 : 99);
	}

	std::map<EntityID, double> StripSystem::squareMetersUnderWay() const {
		std::map<EntityID, double> squareMeters;
		for (const fields::Stretch& stretch : worked->stretches()) {
			const auto found = stretch.strip.work == StripWork::Till ? stripsOf.find(stretch.strip.field) : stripsOf.end();
			if (found != stripsOf.end() && stretch.rows == found->second.rows) {
				squareMeters[stretch.strip.field] += stretch.squareMetersDone();
			}
		}
		return squareMeters;
	}

	double
	StripSystem::squareMetersWorked(const fields::Field& field, const FieldStrips& strips, const std::map<EntityID, double>& underWay) {
		const auto its = underWay.find(field.entity);
		return std::abs(geometry::signedAreaSquareMeters(field.ring)) - strips.unworked.squareMeters() +
			   (its != underWay.end() ? its->second : 0.0);
	}

	double StripSystem::squareMetersUnsown(const fields::Field& field) const {
		const double whole = std::abs(geometry::signedAreaSquareMeters(field.ring));
		const auto	 found = stripsOf.find(field.entity);
		if (found == stripsOf.end() || found->second.sown.inAll == 0) {
			return whole;
		}
		// A field sown all over is left with the rounding along its edge, and with ground at strips' ends too small to work.
		const double left = whole - found->second.sown.squareMeters();
		return left > narrowestRimOf(field.ring) ? left : 0.0;
	}

	void StripSystem::StripAreas::set(const StripKey& key, double squareMeters) {
		const std::int64_t now = std::llround(squareMeters * kSquareMillimetersPerSquareMeter);
		const auto		   known = squareMillimeters.find(key);
		inAll += now - (known != squareMillimeters.end() ? known->second : 0);
		if (now > 0) {
			squareMillimeters[key] = now;
		} else if (known != squareMillimeters.end()) {
			squareMillimeters.erase(known);
		}
	}

	double StripSystem::StripAreas::squareMeters() const {
		return static_cast<double>(inAll) / kSquareMillimetersPerSquareMeter;
	}

	double StripSystem::squareMetersPaidFor(const fields::Field& field, const CropSeed& seed) const {
		const auto its = credits.find(field.entity);
		double	   units = its != credits.end() && its->second.crop == field.crop ? its->second.units : 0.0;
		for (const fields::Stretch& stretch : worked->stretches()) {
			if (stretch.strip.work == StripWork::Sow && stretch.strip.field == field.entity && stretch.crop == field.crop) {
				units += stretch.seedUnits;
			}
		}
		return units / seed.unitsPerSquareMeter;
	}

	std::uint32_t StripSystem::seedToBring(EntityID worker, const OpenStrip& strip, const world::WorldPoint& end) const {
		const EntityID				  field = strip.key.field;
		const auto					  found = stripsOf.find(field);
		const std::optional<CropSeed> seed = found != stripsOf.end() ? seedOf(found->second.crop) : std::nullopt;
		if (!seed.has_value()) {
			return 0;
		}
		if (!isAnyOnHand(*seed) && mayBeginOnCredit(worker, strip, end)) {
			return 0;
		}
		return seed->unitsFor(strip.squareMetersFrom(end) - creditFor(worker, field) / seed->unitsPerSquareMeter);
	}

	bool StripSystem::mayBeginOnCredit(EntityID worker, const OpenStrip& strip, const world::WorldPoint& end) const {
		const auto					  found = stripsOf.find(strip.key.field);
		const std::optional<CropSeed> seed = found != stripsOf.end() ? seedOf(found->second.crop) : std::nullopt;
		return seed.has_value() && isEnoughToBegin(creditFor(worker, strip.key.field), strip.squareMetersFrom(end), *seed);
	}

	double StripSystem::creditFor(EntityID worker, EntityID field) const {
		const auto					  its = credits.find(field);
		const std::optional<CropSeed> seed = its != credits.end() ? seedOf(its->second.crop) : std::nullopt;
		if (!seed.has_value() || its->second.units <= CropSeed::kSlackUnits) {
			return seed.has_value() ? its->second.units : 0.0;
		}
		double units = its->second.units;
		visitClaims([&](EntityID other, const StripKey& key, const Task& task) {
			const bool		 isOnHisWay = other != worker && key.work == StripWork::Sow && key.field == field && worked->stretchOn(key) == nullptr;
			const OpenStrip* strip = isOnHisWay ? find(key) : nullptr;
			if (strip != nullptr) {
				const auto*	 walksTo = std::get_if<StripKey>(&task.chain.source.identity); // none for a job held while he dresses
				const double squareMeters =
					walksTo != nullptr && *walksTo == key ? strip->squareMetersFrom(task.chain.source.position) : strip->squareMeters;
				double brings = 0.0;
				for (const Claim& claim : task.claims) {
					brings += claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == seed->item ? claim.quantity() : 0U;
				}
				units -= std::max(squareMeters * seed->unitsPerSquareMeter - brings, 0.0);
			}
			return units > 0.0;
		});
		return std::max(units, 0.0);
	}

	bool StripSystem::isEnoughToBegin(double credit, double squareMeters, const CropSeed& seed) {
		return credit > CropSeed::kSlackUnits && credit + CropSeed::kSlackUnits >= std::min(squareMeters * seed.unitsPerSquareMeter, 1.0);
	}

	bool StripSystem::isAnyOnHand(const CropSeed& seed) const {
		const auto counted = seeds.onHand.find(seed.item);
		return counted != seeds.onHand.end() && counted->second > 0;
	}

	bool StripSystem::mayBeginStrip(EntityID field, StripWork work) const {
		const auto found = stripsOf.find(field);
		return found != stripsOf.end() && found->second.of(work).mayBegin;
	}

	bool StripSystem::mayKeepStrip(EntityID worker, const StripKey& key) const {
		return key.work == StripWork::Reap || stretchOf(worker, key) != nullptr || isFieldClear(key.field);
	}

	std::optional<StripSystem::SeedShare> StripSystem::seedShareOf(const fields::Field& field) const {
		const std::optional<CropSeed> seed = seedOf(field.crop);
		if (fieldStore == nullptr || worked == nullptr || !seed.has_value()) {
			return std::nullopt;
		}
		const auto					  counted = seeds.onHand.find(seed->item);
		const std::uint32_t			  onHand = counted != seeds.onHand.end() ? counted->second : unitsInStorage(*world, seed->item);
		const std::vector<SharedSeed> shares = shareSeed(seed->item, onHand, {});
		const auto its = std::ranges::find_if(shares, [&](const SharedSeed& share) { return share.field->id == field.id; });
		return SeedShare{.onHand = onHand, .squareMeters = its != shares.end() ? its->covered : 0.0};
	}

	std::vector<StripSystem::SharedSeed>
	StripSystem::shareSeed(std::uint32_t item, std::uint32_t units, const std::map<EntityID, std::uint32_t>& carried) const {
		const std::map<EntityID, double> underWay = squareMetersUnderWay();
		std::vector<SharedSeed>			 shares;
		auto							 left = static_cast<double>(units);
		const auto						 cover = [&left](SharedSeed& share, double squareMeters) {
			  const double taken = std::min(left, std::max(squareMeters, 0.0) * share.unitsPerSquareMeter);
			  share.covered += taken / share.unitsPerSquareMeter;
			  share.fromStorage += taken / share.unitsPerSquareMeter;
			  left -= taken;
		};
		for (const fields::Field& field : fieldStore->all()) {
			if (const std::optional<CropSeed> seed = seedOf(field.crop); seed.has_value() && seed->item == item) {
				const auto	 found = stripsOf.find(field.entity);
				const bool	 isKnown = found != stripsOf.end() && found->second.isCutOnce;
				const double tilled =
					isKnown ? std::max(squareMetersWorked(field, found->second, underWay) - found->second.sown.squareMeters(), 0.0) : 0.0;
				const double unsown = squareMetersUnsown(field);
				const double paidFor = std::clamp(squareMetersPaidFor(field, *seed), 0.0, unsown);
				const auto	 his = carried.find(field.entity);
				const double inHands = his != carried.end() ? std::min(his->second / seed->unitsPerSquareMeter, unsown - paidFor) : 0.0;
				shares.push_back({
					.field = &field,
					.unitsPerSquareMeter = seed->unitsPerSquareMeter,
					.unsown = unsown,
					.tilled = tilled,
					.covered = paidFor + inHands,
					.fromStorage = inHands,
				});
				cover(shares.back(), tilled - shares.back().covered);
			}
		}
		for (SharedSeed& share : shares) {
			cover(share, share.unsown - std::max(share.tilled, share.covered));
		}
		return shares;
	}

	std::uint32_t StripSystem::seedItemOf(EntityID field) const {
		const auto found = stripsOf.find(field);
		const auto seed = found != stripsOf.end() ? seedOf(found->second.crop) : std::nullopt;
		return seed.has_value() ? seed->item : 0U;
	}

	std::uint32_t StripSystem::seedWanted(EntityID field, std::uint32_t item) const {
		const fields::Field* drawn = fieldStore != nullptr ? fieldOf(field) : nullptr;
		const auto			 seed = drawn != nullptr ? seedOf(drawn->crop) : std::nullopt;
		return seed.has_value() && seed->item == item ? unitsWanted(*drawn, *seed) : 0U;
	}

	std::uint32_t StripSystem::unitsWanted(const fields::Field& field, const CropSeed& seed) const {
		// With nothing left to sow, what the field is short by for ground sown beyond its seed is wanted by nobody.
		const double unsown = squareMetersUnsown(field);
		return unsown > 0.0 ? seed.unitsFor(unsown - squareMetersPaidFor(field, seed)) : 0U;
	}

	bool StripSystem::isSeedAwaited(std::uint32_t item) const {
		const auto wanted = seeds.wanted.find(item);
		return wanted != seeds.wanted.end() && seeds.onHand.at(item) < wanted->second;
	}

	float StripSystem::wholeStripSquareMeters() const {
		if (fieldStore == nullptr) {
			return 0.0F;
		}
		const fields::StripSize& size = fieldStore->config().strips;
		return static_cast<float>(size.lengthMm * size.widthMm) / 1.0e6F;
	}

	// Whatever ended his work, a need, an order, or his death, his claim went with it, so nothing has to tell of it.
	void StripSystem::endStretches() {
		for (const fields::Stretch& stretch : worked->stretches()) {
			if (stretch.isEnded) {
				continue;
			}
			if (claims(stretch.worker, stretch.strip) && isStillWanted(stretch)) {
				if (stretch.strip.work == StripWork::Reap) {
					const fields::PlantingId planting = worked->patches()[stretch.strip.patch].use.planting;
					worked->setYield(stretch.strip, world->getSystem<CropSystem>().unitsPerSquareMeter(planting));
				}
				continue;
			}
			worked->end(stretch.strip);
			if (const auto found = stripsOf.find(stretch.strip.field); found != stripsOf.end()) {
				found->second.of(stretch.strip.work).withdraw(stretch.strip); // it would be offered from where the work began
			}
		}
	}

	bool StripSystem::isStillWanted(const fields::Stretch& stretch) const {
		const fields::Field* field = fieldOf(stretch.strip.field);
		if (field == nullptr) {
			return false;
		}
		if (stretch.strip.work == StripWork::Reap) {
			return world->getSystem<CropSystem>().unitsPerSquareMeter(worked->patches()[stretch.strip.patch].use.planting) > 0.0;
		}
		return fields::axesOf(*field) == stretch.rows && (stretch.strip.work == StripWork::Till || stretch.crop == field->crop);
	}

	// A field removed, or with its rows turned, which makes all its strips others.
	void StripSystem::dropLostFields() {
		for (auto each = stripsOf.begin(); each != stripsOf.end();) {
			const fields::Field* field = fieldOf(each->first);
			if (field != nullptr && fields::axesOf(*field) == each->second.rows) {
				++each;
				continue;
			}
			for (const StripWork work : kWorks) {
				endGoal(each->second.of(work)); // whoever has a claim on a strip of it too
			}
			forgetQueued(each->first);
			each = stripsOf.erase(each);
		}
	}

	void StripSystem::followCrops() {
		if (world->tryGetSystem<CropSystem>() == nullptr) {
			return;
		}
		std::erase_if(credits, [this](const auto& each) {
			const fields::Field* field = fieldOf(each.first);
			return field == nullptr || field->crop != each.second.crop;
		});
		for (auto& [entity, strips] : stripsOf) {
			const fields::Field&		  field = *fieldOf(entity);
			const std::optional<CropSeed> seed = seedOf(field.crop);
			const std::uint32_t			  crop = seed.has_value() ? field.crop : 0U;
			if (strips.crop == crop) {
				continue;
			}
			const auto isToSow = [&field](const StripKey& key) { return key.work == StripWork::Sow && key.field == field.entity; };
			endGoal(strips.sow);
			strips.sow.clear();
			strips.toSort.clear();
			std::erase_if(strips.closed, [&](const auto& each) { return isToSow(each.first); });
			std::erase_if(queue, isToSow);
			std::erase_if(foundInTheWay, [&](const FoundClosed& each) { return isToSow(each.strip); });
			for (Tile& tile : strips.tiles) {
				std::erase_if(tile.closed, [&](const fields::ClosedStrip& each) { return isToSow(each.key); });
				tile.isKnownForSowing = false;
			}
			strips.crop = crop;
			if (crop != 0) {
				const fields::StripSize&   tilling = fieldStore->config().strips;
				const assets::Cultivation& grown = *assets::AssetRegistry::Get().getDefinitionById(crop)->cultivation;
				strips.sizes = {tilling, fields::sowingSize(tilling, fields::standMillimeters(grown))};
			}
			strips.warmthDay = std::numeric_limits<std::int64_t>::min();
			strips.cutter.reset(); // it has the other sizes
		}
	}

	void StripSystem::followPlantings() {
		const auto* crops = world->tryGetSystem<CropSystem>();
		if (crops == nullptr) {
			return;
		}
		for (auto& [entity, strips] : stripsOf) {
			for (auto each = strips.ripe.begin(); each != strips.ripe.end();) {
				const std::uint32_t		 index = each->first;
				RipePatch&				 patch = each->second;
				const fields::PlantingId planting = worked->patches()[index].use.planting;
				if (crops->unitsPerSquareMeter(planting) <= 0.0) {
					strips.reap.open.erasePatch(index);
					std::erase_if(queue, [index, field = entity](const StripKey& key) {
						return key.work == StripWork::Reap && key.field == field && key.patch == index;
					});
					each = strips.ripe.erase(each);
					continue;
				}
				if (const bool isPastRipe = patch.isInReach && crops->isPastRipe(planting); isPastRipe != patch.isPastRipe) {
					patch.isPastRipe = isPastRipe;
					strips.reap.open.setPastRipe(index, isPastRipe);
				}
				++each;
			}
		}
	}

	void StripSystem::findRipe() {
		const auto* crops = world->tryGetSystem<CropSystem>();
		if (crops == nullptr) {
			return;
		}
		const std::vector<fields::GroundPatch>& patches = worked->patches();
		for (std::uint32_t index = 0; index < patches.size(); ++index) {
			if (patches[index].ground.empty() || crops->unitsPerSquareMeter(patches[index].use.planting) <= 0.0) {
				continue;
			}
			for (auto& [entity, strips] : stripsOf) {
				if (!strips.ripe.contains(index)) {
					strips.ripe.emplace(index, ripePatchOn(*fieldOf(entity), strips, index));
				}
			}
		}
	}

	StripSystem::RipePatch StripSystem::ripePatchOn(const fields::Field& field, const FieldStrips& strips, std::uint32_t index) const {
		const fields::GroundPatch& patch = worked->patches()[index];
		const auto				   isOnField = [&](const geometry::RegionPolygon& polygon) {
			const auto moved = fields::movedToRows(patch.rows, strips.rows, ringOf(fields::boxOf(polygon.outer)));
			return moved.has_value() && fields::boxOf(moved->outer).meets(strips.box);
		};
		const fields::RowAxes drawnIn{.frame = field.frame, .origin = {}, .rowMillidegrees = 0};
		RipePatch			  ripe;
		ripe.isInReach = fields::canMeet(field.frame, patch.rows.frame) && std::ranges::any_of(patch.ground, isOnField) &&
						 fields::movedToRows(drawnIn, patch.rows, field.ring).has_value();
		if (ripe.isInReach) {
			const auto&				   crops = world->getSystem<CropSystem>();
			const std::uint32_t		   crop = crops.plantings().get(patch.use.planting)->sowing.crop;
			const assets::Cultivation& grown = *assets::AssetRegistry::Get().getDefinitionById(crop)->cultivation;
			ripe.size = fields::sowingSize(fieldStore->config().strips, fields::standMillimeters(grown));
			ripe.isPastRipe = crops.isPastRipe(patch.use.planting);
		}
		return ripe;
	}

	void StripSystem::openNextPatch() {
		for (auto& [entity, strips] : stripsOf) {
			for (auto& [index, ripe] : strips.ripe) {
				if (!ripe.isInReach || ripe.isOpened) {
					continue;
				}
				const fields::GroundPatch& patch = worked->patches()[index];
				ripe.isOpened = true;
				ripe.revision = patch.revision;
				strips.reap.mayBegin = true; // whatever lies on the field
				const fields::StripCutter& cutter = ripe.cutter.emplace(*fieldOf(entity), *worked, index, ripe.size);
				for (const geometry::RegionPolygon& polygon : patch.ground) {
					for (const StripKey& key : cutter.keysTouching(fields::boxOf(polygon.outer), StripWork::Reap)) {
						queueCut(strips, key);
					}
				}
				return;
			}
		}
	}

	void StripSystem::reapGround(const fields::Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground) {
		auto&					 crops = world->getSystem<CropSystem>();
		const fields::PlantingId planting = worked->patches()[stretch.strip.patch].use.planting;
		std::uint32_t			 units = 0;
		if (crops.plantings().get(planting) == nullptr) { // it died back under him, and what he had cut by then is kept
			units = static_cast<std::uint32_t>(stretch.squareMetersDone() * stretch.unitsPerSquareMeter + CropSeed::kSlackUnits);
		} else if (!ground.empty()) {
			units = crops.reap(planting, stretch.rows, ground, stretch.unitsPerSquareMeter);
		}
		if (units == 0) {
			return;
		}
		const assets::Cultivation& crop = *assets::AssetRegistry::Get().getDefinitionById(stretch.crop)->cultivation;
		Goods					   reaped = makeGoods(*world, crop.product.itemDefName, units);
		if (!onDropResource) {
			spend(*world, std::move(reaped));
			return;
		}
		const world::WorldPoint at = fields::placeOf(stretch.rows, stretch.middleAhead());
		onDropResource(std::move(reaped), at, at);
	}

	bool StripSystem::isLeftToReap(EntityID field, const FieldStrips& strips) const {
		const auto isToOpen = [](const auto& each) {
			return each.second.isInReach && !each.second.isOpened;
		};
		const auto isReachable = [&strips](const OpenStrip& strip) {
			return !strips.reap.open.isOffMesh(strip.key);
		};
		const auto isReaped = [field](const fields::Stretch& stretch) {
			return stretch.strip.work == StripWork::Reap && stretch.strip.field == field;
		};
		if (std::ranges::any_of(strips.ripe, isToOpen) || std::ranges::any_of(strips.reap.open.all(), isReachable) ||
			std::ranges::any_of(worked->stretches(), isReaped)) {
			return true;
		}
		if (strips.ripe.empty()) {
			return false;
		}
		for (auto queued = firstQueued(field); queued != queue.end() && queued->field == field; ++queued) {
			if (queued->work == StripWork::Reap) {
				return true;
			}
		}
		return false;
	}

	void StripSystem::sowGround(const fields::Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground) {
		if (!ground.empty()) {
			world->getSystem<CropSystem>().sow(stretch.strip.field, stretch.crop, stretch.rows, ground);
		}
		const auto its = credits.find(stretch.strip.field);
		if (const std::optional<CropSeed> seed = seedOf(stretch.crop);
			seed.has_value() && its != credits.end() && its->second.crop == stretch.crop) {
			its->second.units += stretch.seedUnits - squareMetersOf(ground) * seed->unitsPerSquareMeter;
		}
	}

	bool StripSystem::joinGround() {
		if (cutAgainUnderJoined()) {
			return true;
		}
		const std::optional<StripKey> joined =
			worked->joinEnded([this](const fields::Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground) {
				if (stretch.strip.work == StripWork::Sow) {
					sowGround(stretch, ground);
				} else {
					reapGround(stretch, ground);
				}
			});
		if (!joined) {
			return false;
		}
		cutAgainUnderJoined();
		// What is left of the strip is cut at once, for the queue can hold a whole field.
		const auto found = stripsOf.find(joined->field);
		if (found != stripsOf.end() && found->second.isKnown(*joined)) {
			cut(found->second, *joined);
			if (joined->work == StripWork::Sow) {
				// Its seed is counted with the stretch no longer, so the ground is counted as Sown from now on.
				const fields::StripCutter& cutter = cutterOf(*fieldOf(joined->field), found->second);
				for (const StripKey& under : stripsAcross(found->second.sizes, *joined, StripWork::Till)) {
					found->second.sown.set(under, squareMetersOf(cutter.groundOf(under, fields::GroundState::Sown)));
				}
			}
		}
		return true;
	}

	bool StripSystem::cutAgainUnderJoined() {
		const std::vector<fields::WorkedGround::Joined> joined = worked->takeJoined();
		if (joined.empty()) {
			return false;
		}
		for (auto& [entity, strips] : stripsOf) {
			strips.cutter.reset();
			for (auto& [index, patch] : strips.ripe) {
				patch.cutter.reset();
				const fields::GroundPatch& ground = worked->patches()[index];
				if (!patch.isOpened || patch.revision == ground.revision) {
					continue;
				}
				patch.revision = ground.revision;
				const fields::StripCutter& cutter = patch.cutter.emplace(*fieldOf(entity), *worked, index, patch.size);
				for (const fields::WorkedGround::Joined& each : joined) {
					if (const auto moved = fields::movedToRows(worked->patches()[each.patch].rows, ground.rows, ringOf(each.box))) {
						for (const StripKey& key : cutter.keysTouching(fields::boxOf(moved->outer), StripWork::Reap)) {
							queueCut(strips, key);
						}
					}
				}
			}
			for (const fields::WorkedGround::Joined& each : joined) {
				const auto moved = fields::movedToRows(worked->patches()[each.patch].rows, strips.rows, ringOf(each.box));
				if (!moved) {
					continue;
				}
				const geometry::TreeBox box = fields::boxOf(moved->outer);
				if (std::ranges::none_of(strips.tiles, [&box](const Tile& tile) { return tile.box.meets(box); })) {
					continue;
				}
				for (const StripWork work : kGroundWorks) {
					for (const StripKey& key : cutterOf(*fieldOf(entity), strips).keysTouching(box, work)) {
						if (strips.closed.contains(key)) {
							queueCut(strips, key);
						}
					}
				}
			}
		}
		return true;
	}

	void StripSystem::readTiles() {
		std::size_t tilesLeft = kTilesReadPerUpdate;
		for (const fields::Field& field : fieldStore->all()) {
			if (field.entity == kInvalidEntity) {
				continue;
			}
			const auto [found, isNew] = stripsOf.try_emplace(field.entity);
			if (isNew) {
				const fields::RowAxes drawnIn{.frame = field.frame, .origin = {}, .rowMillidegrees = 0};
				found->second.rows = fields::axesOf(field);
				found->second.box = fields::boxOf(fields::movedToRows(drawnIn, found->second.rows, field.ring).value().outer);
				found->second.sizes = fieldStore->config().strips;
				found->second.storageVersion = storageVersion;
			}
			readTilesOf(field, found->second, tilesLeft);
		}
	}

	void StripSystem::readTilesOf(const fields::Field& field, FieldStrips& strips, std::size_t& tilesLeft) {
		const std::span<const TileGround> ground = groundTaken(field.entity);
		if (ground.size() != strips.tiles.size()) {
			strips.tiles.clear();
			strips.closed.clear();
			strips.till.clear();
			strips.sow.clear();
			strips.reap.clear();
			strips.ripe.clear();
			strips.unworked = {};
			strips.sown = {};
			strips.isCutOnce = false;
			forgetQueued(field.entity);
			for (const TileGround& each : ground) {
				strips.tiles.push_back({.box = fields::boxOf(fields::inRows(strips.rows, each.corners))});
			}
		}
		for (std::size_t index = 0; index < ground.size() && tilesLeft > 0; ++index) {
			const Tile& seen = strips.tiles[index];
			const bool	isBehind = ground[index].revision != seen.revision || (strips.crop != 0 && !seen.isKnownForSowing);
			if (ground[index].known != seen.isKnown || (seen.isKnown && isBehind)) {
				readTile(field, strips, index, ground[index]);
				--tilesLeft;
			}
		}
	}

	void StripSystem::readTile(const fields::Field& field, FieldStrips& strips, std::size_t index, const TileGround& ground) {
		// Without a crop it is as good as no strips for sowing at all: its tiles are read again once there is one.
		const std::span<const StripWork> works = std::span(kGroundWorks).first(strips.crop != 0 ? kGroundWorks.size() : 1U);
		Tile&							 tile = strips.tiles[index];
		tile.revision = ground.revision;
		tile.isKnown = ground.known;
		tile.isKnownForSowing = ground.known && strips.crop != 0;
		tile.closed.clear();
		if (ground.known) {
			for (const GroundTaken& taken : ground.taken) {
				for (const StripWork work : works) {
					std::ranges::move(
						closedBy(taken, field.entity, strips.rows, strips.sizes.of(work), work), std::back_inserter(tile.closed)
					);
				}
			}
			mergeByKey(tile.closed);
		}
		for (const StripWork work : works) {
			closeUnderTile(field, strips, tile, work);
		}
	}

	void StripSystem::closeUnderTile(const fields::Field& field, FieldStrips& strips, const Tile& tile, StripWork work) {
		const fields::StripSize& size = strips.sizes.of(work);
		std::vector<const Tile*> near;
		for (const Tile& each : strips.tiles) {
			if (each.box.meets(widened(tile.box, size))) {
				near.push_back(&each);
			}
		}
		for (const StripKey& key : cutterOf(field, strips).keysTouching(tile.box, work)) {
			bool		  isKnown = true;
			std::uint64_t closed = 0;
			for (const Tile* each : near) {
				if (!liesOver(each->box, key, size)) {
					continue;
				}
				isKnown = isKnown && each->isKnownFor(work);
				const auto found = std::ranges::lower_bound(each->closed, key, {}, &fields::ClosedStrip::key);
				closed |= found != each->closed.end() && found->key == key ? found->halfMetres : 0U;
			}
			if (!isKnown) {
				strips.closed.erase(key);
				queue.erase(key);
				if (worked->stretchOn(key) == nullptr) {
					strips.of(work).erase(key);
					sortAgain(strips, key);
				}
				continue;
			}
			const auto [known, isNew] = strips.closed.try_emplace(key, closed);
			if (isNew || known->second != closed) {
				known->second = closed;
				queueCut(strips, key);
			}
		}
	}

	void StripSystem::lookAgain() {
		if (foundInTheWay.empty()) {
			return;
		}
		const FoundClosed next = foundInTheWay.front();
		foundInTheWay.pop_front();
		FieldStrips& strips = stripsOf.at(next.strip.field);
		const auto	 known = strips.closed.find(next.strip);
		if (known != strips.closed.end() && ((known->second >> next.halfMetre) & 1U) != 0) {
			return; // its tile has been read since, and tells when it is gone
		}
		if (known == strips.closed.end() || isTakenNow(strips.rows, next.strip, strips.sizes.of(next.strip.work), next.halfMetre)) {
			foundInTheWay.push_back(next);
		} else {
			queueCut(strips, next.strip);
		}
	}

	void StripSystem::queueCut(FieldStrips& strips, const StripKey& key) {
		if (worked->stretchOn(key) != nullptr) {
			return;
		}
		if (key.work == StripWork::Sow && !cutterOf(*fieldOf(key.field), strips).mayHaveTilled(key)) {
			strips.sow.erase(key);
			return;
		}
		queue.insert(key);
	}

	void StripSystem::cutNext() {
		EntityID field = nextCut;
		for (std::size_t count = 0; count < stripsCutPerUpdate && !queue.empty(); ++count) {
			const auto	   queued = firstQueued(field);
			const StripKey key = queued != queue.end() ? *queued : *queue.begin();
			if (count > 0 && key.field != field) {
				return;
			}
			field = key.field;
			nextCut = field + 1;
			cut(stripsOf.at(field), key);
		}
	}

	std::vector<geometry::RegionPolygon> StripSystem::cut(FieldStrips& strips, const StripKey& key) {
		queue.erase(key);
		++stripsCutCount;
		const fields::StripCutter& cutter = cutterFor(strips, key);
		std::uint64_t			   closed = key.work != StripWork::Reap ? strips.closed.at(key) : 0U;
		for (const FoundClosed& each : foundInTheWay) {
			if (each.strip == key) {
				closed |= std::uint64_t{1} << static_cast<std::uint64_t>(each.halfMetre);
			}
		}
		std::vector<geometry::RegionPolygon> ground = cutter.open(key, closed);
		if (key.work == StripWork::Till) {
			strips.unworked.set(key, squareMetersOf(closed != 0 ? cutter.open(key) : ground));
			strips.sown.set(key, squareMetersOf(cutter.groundOf(key, fields::GroundState::Sown)));
		}
		WorkStrips& its = strips.of(key.work);
		sortAgain(strips, key);
		if (ground.empty()) {
			its.erase(key);
			return ground;
		}
		const fields::RowAxes& rows = rowsOf(strips, key);
		if (key.work != StripWork::Reap) {
			const std::uint64_t halfMetres = halfMetresUnder(ground, key, strips.sizeOf(key));
			its.halfMetres[key] = key.work == StripWork::Sow ? upToClosed(halfMetres, closed) : halfMetres;
		}
		const Ends		   ends = endsOf(ground);
		const std::int64_t length = strips.sizeOf(key).lengthMm;
		const std::int64_t start = key.segment * length;
		const Vec2i64	   beforeFirst = ends.low - Vec2i64{fields::kLeastWorkedMm, 0};
		const Vec2i64	   pastLast = ends.high + Vec2i64{fields::kLeastWorkedMm, 0};

		OpenStrip strip{
			.key = key,
			.firstEnd = fields::placeOf(rows, ends.low),
			.lastEnd = fields::placeOf(rows, ends.high),
			.isWorkedToFirst = beforeFirst.x > start && cutter.isWorkedAt(beforeFirst, key.work),
			.isWorkedToLast = pastLast.x < start + length && cutter.isWorkedAt(pastLast, key.work),
			.squareMeters = static_cast<float>(squareMetersOf(ground)),
			.firstSquareMeters = static_cast<float>(ends.lowSquareMeters),
			.lastSquareMeters = static_cast<float>(ends.highSquareMeters),
			.isPastRipe = key.work == StripWork::Reap && strips.ripe.at(key.patch).isPastRipe,
		};
		strip.storageMeters = storageMetersFrom(strip);
		if (key.work == StripWork::Sow && its.open.find(key) == nullptr && isBesideTilling(strips, key)) {
			its.waiting.insert_or_assign(key, strip);
		} else {
			its.waiting.erase(key);
			its.open.put(strip);
		}
		return ground;
	}

	// One field an update, so a container set down never has every strip there is measured at once.
	void StripSystem::lookAtStorage() {
		if (stripsOf.empty()) {
			return;
		}
		if (std::vector<world::WorldPoint> now = sharedStorage(*world); now != storage) {
			storage = std::move(now);
			++storageVersion;
		}
		const auto behind =
			std::ranges::find_if(stripsOf, [this](const auto& each) { return each.second.storageVersion != storageVersion; });
		if (behind != stripsOf.end()) {
			behind->second.storageVersion = storageVersion;
			for (const StripWork work : kWorks) {
				behind->second.of(work).open.measureStorage([this](const OpenStrip& strip) { return storageMetersFrom(strip); });
			}
		}
	}

	// With what the decisions since the last update left over. The fields take turns by entity. A turn lasts until the field is
	// looked over, or the ground changes and its look has to begin anew: else one too large to be looked over between two
	// changes would hold up all the others.
	void StripSystem::lookAtGround() {
		const auto* navigation = world->tryGetSystem<NavigationSystem>();
		if (navigation != nullptr && navigation->hasMesh()) {
			const std::uint64_t epoch = navigation->labelsEpoch();
			if (isTurnBegun && epoch != turnEpoch) {
				++nextLookedAt;
			}
			isTurnBegun = false;
			turnEpoch = epoch;
			const auto isAwaited = [](const auto& each) {
				return std::ranges::any_of(kWorks, [&each](StripWork work) { return each.second.of(work).open.isAwaited(); });
			};
			while (asks.left > 0) {
				const auto from = stripsOf.lower_bound(nextLookedAt);
				auto	   next = std::find_if(from, stripsOf.end(), isAwaited);
				if (next == stripsOf.end()) {
					next = std::find_if(stripsOf.begin(), from, isAwaited);
					if (next == from) {
						break;
					}
				}
				isTurnBegun = std::ranges::any_of(kWorks, [&, &strips = next->second](StripWork work) {
					OpenStrips& open = strips.of(work).open;
					return open.isAwaited() && !open.lookOver(*navigation, asks);
				});
				nextLookedAt = next->first + (isTurnBegun ? 0 : 1);
			}
		}
		asks.left = std::min(asks.left, 0) + GroundAsks::kAnUpdate;
	}

	void StripSystem::lookAtSeed() {
		// What was just taken from storage would else be counted there and in his hands.
		std::map<EntityID, std::uint32_t> carried = seedInSowersHands();
		if (--seeds.updatesLeft <= 0 || fieldsCounted != fieldStore->version() || storageCounted != storageVersion || carried != seedCarried) {
			seedCarried = std::move(carried);
			countSeed();
		}
		for (auto& [entity, strips] : stripsOf) {
			strips.till.mayBegin = false;
		}
		for (const auto& [item, units] : seeds.onHand) {
			for (const SharedSeed& share : shareSeed(item, units, seedCarried)) {
				if (const auto found = stripsOf.find(share.field->entity); found != stripsOf.end()) {
					// On what is paid for alone only the last of a field is tilled: else a whole strip would be for part of a unit.
					const bool isAnyFromStorage = share.fromStorage * share.unitsPerSquareMeter > CropSeed::kSlackUnits;
					const bool isAllCovered = (share.unsown - share.covered) * share.unitsPerSquareMeter <= CropSeed::kSlackUnits;
					found->second.till.mayBegin =
						found->second.isCutOnce && isFieldClear(share.field->entity) && (isAnyFromStorage || isAllCovered) &&
						(share.covered - share.tilled) * share.unitsPerSquareMeter > CropSeed::kSlackUnits;
				}
			}
		}
		keepSowingBehindTilling();
		for (auto& [entity, strips] : stripsOf) {
			strips.sow.mayBegin = mayBeginSowing(entity, strips);
		}
	}

	void StripSystem::keepSowingBehindTilling() {
		std::vector<StripKey> held;
		visitClaims([&held](EntityID, const StripKey& key, const Task&) {
			held.push_back(key);
			return true;
		});
		std::ranges::transform(worked->stretches(), std::back_inserter(held), &fields::Stretch::strip);
		std::ranges::sort(held);
		const auto repeated = std::ranges::unique(held);
		held.erase(repeated.begin(), repeated.end());
		std::vector<StripKey> changed;
		std::ranges::set_symmetric_difference(held, heldStrips, std::back_inserter(changed));
		heldStrips = std::move(held);
		for (const StripKey& key : changed) {
			if (const auto found = stripsOf.find(key.field); found != stripsOf.end()) {
				sortAgain(found->second, key);
			}
		}
		std::size_t sorted = 0;
		std::size_t moved = 0;
		for (auto& [entity, strips] : stripsOf) {
			const bool isDue = strips.till.mayBegin && !isLeftToReap(entity, strips);
			if (strips.isTillingDue != isDue) {
				strips.isTillingDue = isDue;
				strips.isTillingHeld = strips.isTillingDue;
				if (strips.isTillingDue) {
					for (const OpenStrip& strip : strips.sow.open.all()) {
						strips.toSort.insert(strips.toSort.end(), strip.key);
					}
				} else {
					for (const auto& [key, strip] : strips.sow.waiting) {
						strips.toSort.insert(strips.toSort.end(), key);
					}
				}
			}
			// Nothing tells when the ends of a strip to till are found to be off the mesh, so one that waits is asked again an update.
			if (!strips.sow.waiting.empty()) {
				auto next = strips.sow.waiting.upper_bound(strips.lastAskedOfWaiting);
				next = next != strips.sow.waiting.end() ? next : strips.sow.waiting.begin();
				strips.lastAskedOfWaiting = next->first;
				strips.toSort.insert(next->first);
			}
			while (!strips.toSort.empty() && sorted < kStripsSortedPerUpdate && moved < kStripsMovedPerUpdate) {
				const StripKey key = *strips.toSort.begin();
				strips.toSort.erase(strips.toSort.begin());
				moved += sortToSow(strips, key) ? 1U : 0U;
				++sorted;
			}
			strips.isTillingHeld = strips.isTillingHeld && !strips.toSort.empty();
			strips.till.mayBegin = strips.isTillingDue && !strips.isTillingHeld;
		}
	}

	std::map<EntityID, std::uint32_t> StripSystem::seedInSowersHands() const {
		std::map<EntityID, std::uint32_t> units;
		visitClaims([&](EntityID, const StripKey& strip, const Task& task) {
			if (strip.work == StripWork::Sow && chainItem(task) == seedItemOf(strip.field)) {
				if (const std::uint32_t cargo = taskCargo(task); cargo > 0) {
					units[strip.field] += cargo;
				}
			}
			return true;
		});
		return units;
	}

	void StripSystem::sortAgain(FieldStrips& strips, const StripKey& changed) {
		if (strips.crop == 0 || changed.work == StripWork::Reap) {
			return;
		}
		if (changed.work == StripWork::Sow) {
			strips.toSort.insert(changed);
			return;
		}
		for (const StripKey& key : stripsAcross(strips.sizes, changed, StripWork::Sow)) {
			strips.toSort.insert(key);
		}
	}

	bool StripSystem::sortToSow(FieldStrips& strips, const StripKey& key) const {
		WorkStrips& sow = strips.sow;
		if (!std::ranges::binary_search(heldStrips, key) && isBesideTilling(strips, key)) {
			const OpenStrip* strip = sow.open.find(key);
			if (strip == nullptr) {
				return false;
			}
			sow.waiting.insert_or_assign(key, *strip);
			sow.open.erase(key);
			return true;
		}
		const auto found = sow.waiting.find(key);
		if (found == sow.waiting.end() || queue.contains(key)) { // its ground has changed, and the cut sorts it again
			return false;
		}
		found->second.storageMeters = storageMetersFrom(found->second); // storage may have changed while it waited
		sow.open.put(found->second);
		sow.waiting.erase(found);
		return true;
	}

	// Ground to till that something lies between, a wall say, doesn't count: nobody who sows here may have a way to it. What is
	// closed doesn't either, as the corner of a stump's half metre that a wider strip takes in, nor a strip with both ends off
	// the mesh.
	bool StripSystem::isBesideTilling(const FieldStrips& strips, const StripKey& key) const {
		const auto own = strips.sow.halfMetres.find(key);
		return own != strips.sow.halfMetres.end() &&
			   std::ranges::any_of(stripsAcross(strips.sizes, key, StripWork::Till), [&](const StripKey& beside) {
				   const auto toTill = strips.till.halfMetres.find(beside);
				   return toTill != strips.till.halfMetres.end() && (toTill->second & own->second) != 0 &&
						  ((strips.isTillingDue && !strips.till.open.isOffMesh(beside)) || std::ranges::binary_search(heldStrips, beside));
			   });
	}

	bool StripSystem::mayBeginSowing(EntityID field, FieldStrips& strips) {
		const fields::Field&		  drawn = *fieldOf(field);
		const std::optional<CropSeed> seed = seedOf(strips.crop);
		if (!seed.has_value() || !strips.isCutOnce || strips.sow.open.all().empty() || !isFieldClear(field) || !isWarmEnough(drawn, strips)) {
			return false;
		}
		if (isAnyOnHand(*seed)) {
			return true;
		}
		const double credit = creditFor(kInvalidEntity, field);
		if (credit <= CropSeed::kSlackUnits) {
			return false;
		}
		double squareMeters = 0.0;
		for (const OpenStrip& strip : strips.sow.open.all()) {
			squareMeters += strip.squareMeters;
		}
		return isEnoughToBegin(credit, squareMeters, *seed);
	}

	bool StripSystem::isWarmEnough(const fields::Field& field, FieldStrips& strips) const {
		const auto&		   time = world->getSystem<TimeSystem>();
		const std::int64_t today = time.gameDay();
		if (strips.warmthDay != today) {
			const geometry::Vec2d	   within = geometry::interiorPoint(geometry::RegionPolygon{field.ring, {}});
			const world::WorldPoint	   place = field.frame.point(Vec2i64{std::llround(within.x), std::llround(within.y)});
			const assets::Cultivation& grown = *assets::AssetRegistry::Get().getDefinitionById(strips.crop)->cultivation;
			strips.warmthDay = today;
			strips.isWarm = world->getSystem<WeatherSystem>().dailyMeanTemperature(place, time.middayOf(today)) >= grown.sowAtLeastC;
		}
		return strips.isWarm;
	}

	void StripSystem::countSeed() {
		seeds.updatesLeft = SeedCount::kUpdatesBetweenCounts;
		fieldsCounted = fieldStore->version();
		storageCounted = storageVersion;
		seeds.onHand.clear();
		seeds.wanted.clear();
		for (const fields::Field& field : fieldStore->all()) {
			if (const std::optional<CropSeed> seed = seedOf(field.crop); seed.has_value()) {
				seeds.onHand.try_emplace(seed->item, 0U);
				seeds.wanted[seed->item] += unitsWanted(field, *seed);
			}
		}
		countInStorage(*world, seeds.onHand);
	}

	void StripSystem::keepGoal(EntityID field, FieldStrips& strips, StripWork work) {
		auto&		 registry = GoalTaskRegistry::Get();
		WorkStrips& its = strips.of(work);
		const bool	 isHeld = its.goalId != 0 && registry.getGoal(its.goalId) != nullptr; // it goes with the field's own
		if (!its.mayBegin || its.open.all().empty()) {
			if (isHeld && !isAnyHeld(field, strips.rows.rowMillidegrees, work)) {
				endGoal(its);
			}
			return;
		}
		const GoalTask* root = registry.getGoalByDestination(field);
		if (isHeld || root == nullptr || root->type != GoalType::Field) {
			return;
		}
		GoalTask goal;
		goal.type = work == StripWork::Till ? GoalType::Till : work == StripWork::Sow ? GoalType::Sow : GoalType::Reap;
		goal.owner = GoalOwner::StripSystem;
		goal.destinationEntity = field;
		goal.destinationPosition = root->destinationPosition;
		goal.parentGoalId = root->id;
		goal.status = GoalStatus::Available;
		its.goalId = registry.createGoal(std::move(goal));
	}

	void StripSystem::endGoal(WorkStrips& strips) {
		GoalTaskRegistry::Get().removeGoal(strips.goalId);
		strips.goalId = 0;
	}

	bool StripSystem::claims(EntityID worker, const StripKey& key) const {
		const Task* task = world->isAlive(worker) ? world->getComponent<Task>(worker) : nullptr;
		return task != nullptr && std::ranges::any_of(task->claims, [&key](const Claim& claim) {
				   const StripKey* strip = claim.target().stripKey();
				   return strip != nullptr && *strip == key;
			   });
	}

	bool StripSystem::isUnderEnded(const FieldStrips& strips, const StripKey& key) const {
		return std::ranges::any_of(worked->stretches(), [&](const fields::Stretch& stretch) {
			const auto moved = stretch.isEnded && stretch.strip.work == key.work
								   ? fields::movedToRows(stretch.rows, rowsOf(strips, key), stretch.ground)
								   : std::nullopt;
			return moved.has_value() && liesOver(fields::boxOf(moved->outer), key, strips.sizeOf(key));
		});
	}

	bool StripSystem::isAnyHeld(EntityID field, std::int32_t rowMillidegrees, StripWork work) const {
		const auto isOne = [&](const StripKey& strip) {
			return strip.field == field && strip.work == work && (work == StripWork::Reap || strip.rowMillidegrees == rowMillidegrees);
		};
		bool isAny = std::ranges::any_of(worked->stretches(), isOne, &fields::Stretch::strip);
		if (!isAny) {
			visitClaims([&](EntityID, const StripKey& strip, const Task&) {
				isAny = isOne(strip);
				return !isAny;
			});
		}
		return isAny;
	}

	void StripSystem::visitClaims(const std::function<bool(EntityID worker, const StripKey& strip, const Task& task)>& visit) const {
		bool	   goesOn = true;
		const auto visitThose = [&](EntityID worker, const Task& task) {
			for (const Claim& claim : task.claims) {
				if (const StripKey* strip = claim.target().stripKey(); goesOn && strip != nullptr) {
					goesOn = visit(worker, *strip, task);
				}
			}
			return goesOn;
		};
		world->visitEach<Task>(visitThose);
		// A job waiting for its colonist to dress is claimed by nobody's task.
		if (const auto* decisions = world->tryGetSystem<AIDecisionSystem>()) {
			decisions->visitHeldJobs(visitThose);
		}
	}

	const fields::StripCutter& StripSystem::cutterOf(const fields::Field& field, FieldStrips& strips) {
		if (!strips.cutter) {
			strips.cutter.emplace(field, *worked, strips.sizes);
		}
		return *strips.cutter;
	}

	const fields::StripCutter& StripSystem::cutterFor(FieldStrips& strips, const StripKey& key) {
		const fields::Field& field = *fieldOf(key.field);
		if (key.work != StripWork::Reap) {
			return cutterOf(field, strips);
		}
		RipePatch& ripe = strips.ripe.at(key.patch);
		if (!ripe.cutter) {
			ripe.cutter.emplace(field, *worked, key.patch, ripe.size);
		}
		return *ripe.cutter;
	}

	const fields::RowAxes& StripSystem::rowsOf(const FieldStrips& strips, const StripKey& key) const {
		return key.work == StripWork::Reap ? worked->patches()[key.patch].rows : strips.rows;
	}

	const fields::Field* StripSystem::fieldOf(EntityID entity) const {
		const auto found = std::ranges::find(fieldStore->all(), entity, &fields::Field::entity);
		return found != fieldStore->all().end() ? &*found : nullptr;
	}

	float StripSystem::storageMetersFrom(const OpenStrip& strip) const {
		if (storage.empty()) {
			return 0.0F;
		}
		float nearest = std::numeric_limits<float>::max();
		for (const world::WorldPoint& place : storage) {
			nearest = std::min({nearest, metersApart(strip.firstEnd, place), metersApart(strip.lastEnd, place)});
		}
		return nearest;
	}

	bool StripSystem::isAnyQueued(EntityID field) const {
		const auto first = firstQueued(field);
		return first != queue.end() && first->field == field;
	}

	std::set<StripKey>::const_iterator StripSystem::firstQueued(EntityID field) const {
		return queue.lower_bound({.field = field, .rowMillidegrees = std::numeric_limits<std::int32_t>::min()});
	}

	void StripSystem::forgetQueued(EntityID field) {
		std::erase_if(queue, [field](const StripKey& key) { return key.field == field; });
		std::erase_if(foundInTheWay, [field](const FoundClosed& each) { return each.strip.field == field; });
	}

} // namespace ecs
