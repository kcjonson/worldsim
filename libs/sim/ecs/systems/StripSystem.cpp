#include "StripSystem.h"

#include "AIDecisionSystem.h"
#include "NavigationSystem.h"

#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"

#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <utility>

namespace ecs {

	using fields::StripKey;
	using geometry::Vec2i64;

	namespace {

		// The clearing's round reads one an update, so this falls behind only when rows are turned.
		constexpr std::size_t kTilesReadPerUpdate = 4;

		constexpr double kSquareMillimetersPerSquareMeter = 1.0e6;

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
		closedBy(const GroundTaken& taken, EntityID field, const fields::RowAxes& rows, const fields::StripSize& size) {
			const geometry::Ring outline = fields::inRows(rows, taken.outline.empty() ? world::PointRing{taken.position} : taken.outline);
			return fields::closedBy(field, rows.rowMillidegrees, size, outline);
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
		};
		/// Where work on a piece of ground begins from either side, across the rows from where its worker stands.
		Ends endsOf(const geometry::RegionPolygon& piece) {
			const geometry::TreeBox box = fields::boxOf(piece.outer);
			const auto				low = std::llround(box.lowX);
			const auto				high = std::llround(box.highX);
			return {
				.low = {low, fields::middleAhead(piece, low, high, 0.0).y}, .high = {high, fields::middleAhead(piece, high, low, 0.0).y}
			};
		}
		/// The two ends of all the pieces along the row.
		Ends endsOf(const std::vector<geometry::RegionPolygon>& ground) {
			Ends ends = endsOf(ground.front());
			for (const geometry::RegionPolygon& piece : ground) {
				const Ends own = endsOf(piece);
				ends.low = own.low.x < ends.low.x ? own.low : ends.low;
				ends.high = own.high.x > ends.high.x ? own.high : ends.high;
			}
			return ends;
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

	void StripSystem::update(float /*deltaTime*/) {
		if (fieldStore == nullptr || worked == nullptr || !groundTaken) {
			return;
		}
		endStretches();
		dropLostFields();
		lookAtStorage();
		// The cutter made for it is kept for whoever begins a strip after it.
		const bool isJoined = joinGround();
		if (!isJoined) {
			readTiles();
			lookAgain();
			cutNext();
		}
		if (!isJoined) {
			for (auto& [field, strips] : stripsOf) {
				if (queue.empty()) {
					strips.cutter.reset();
				}
				strips.isCutOnce =
					strips.isCutOnce || (!strips.tiles.empty() && !isAnyQueued(field) && std::ranges::all_of(strips.tiles, &Tile::isKnown));
			}
		}
		lookAtSeed();
		for (auto& [field, strips] : stripsOf) {
			keepGoal(field, strips);
		}
		lookAtGround();
	}

	std::span<const OpenStrip> StripSystem::openStrips(EntityID field) const {
		const auto found = stripsOf.find(field);
		return found != stripsOf.end() ? found->second.open.all() : std::span<const OpenStrip>{};
	}

	OpenStrips* StripSystem::stripsToChoose(EntityID field) {
		const auto found = stripsOf.find(field);
		return found != stripsOf.end() ? &found->second.open : nullptr;
	}

	const OpenStrip* StripSystem::find(const StripKey& key) const {
		const auto found = stripsOf.find(key.field);
		return found != stripsOf.end() ? found->second.open.find(key) : nullptr;
	}

	bool StripSystem::beginStretch(EntityID worker, const StripKey& key, const world::WorldPoint& from) {
		if (const fields::Stretch* begun = worked->stretchOn(key)) {
			return begun->worker == worker && !begun->isEnded;
		}
		const auto found = stripsOf.find(key.field);
		if (found == stripsOf.end() || !isFieldClear(key.field) || !found->second.closed.contains(key) ||
			isUnderEnded(found->second, key)) {
			return false;
		}
		FieldStrips&	   strips = found->second;
		const Vec2i64	   start = fields::inRows(strips.rows, {from}).front();
		std::int64_t	   nearest = std::numeric_limits<std::int64_t>::max();
		fields::Stretch	   stretch{.strip = key, .worker = worker, .rows = strips.rows};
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
		stretch.outline = cutterOf(*fieldOf(key.field), strips).outlineAbout(key);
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

	geometry::TreeBox StripSystem::halfMetreBox(const StripKey& key, std::int32_t halfMetre) const {
		const fields::StripSize& size = fieldStore->config().strips;
		const Vec2i64			 low = lowCornerOf(key, halfMetre, size);
		return {
			.lowX = static_cast<double>(low.x),
			.lowY = static_cast<double>(low.y),
			.highX = static_cast<double>(low.x + fields::kHalfMetreMm),
			.highY = static_cast<double>(low.y + size.widthMm)
		};
	}

	bool StripSystem::enterHalfMetre(const fields::Stretch& stretch, std::int32_t halfMetre) {
		if (isTakenNow(stretch.rows, stretch.strip, halfMetre)) {
			foundInTheWay.push_back({.strip = stretch.strip, .halfMetre = halfMetre});
			return false;
		}
		if (turnUnder) {
			const fields::StripSize& size = fieldStore->config().strips;
			const std::int64_t		 low = lowCornerOf(stretch.strip, halfMetre, size).x;
			turnUnder(cornersOf(stretch.rows, stretch.strip, halfMetre, size), [&](const world::WorldPoint& place) {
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

	bool StripSystem::isTakenNow(const fields::RowAxes& rows, const StripKey& key, std::int32_t halfMetre) const {
		if (!takenNow) {
			return false;
		}
		const fields::StripSize& size = fieldStore->config().strips;
		return std::ranges::any_of(takenNow(key.field, cornersOf(rows, key, halfMetre, size)), [&](const GroundTaken& taken) {
			const std::vector<fields::ClosedStrip> closed = closedBy(taken, key.field, rows, size);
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
			if (const auto found = stripsOf.find(stretch.strip.field); found != stripsOf.end() && stretch.rows == found->second.rows) {
				squareMeters[stretch.strip.field] += geometry::regionAreaSquareMeters(stretch.ground) * stretch.workedMm /
													 static_cast<double>(std::abs(stretch.to - stretch.from));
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

	bool StripSystem::mayBeginStrip(EntityID field) const {
		const auto found = stripsOf.find(field);
		return found != stripsOf.end() && found->second.mayBegin;
	}

	bool StripSystem::mayKeepStrip(EntityID worker, const StripKey& key) const {
		return stretchOf(worker, key) != nullptr || isFieldClear(key.field);
	}

	std::optional<StripSystem::SeedShare> StripSystem::seedShareOf(const fields::Field& field) const {
		const std::optional<CropSeed> seed = seedOf(field.crop);
		if (fieldStore == nullptr || worked == nullptr || !seed.has_value()) {
			return std::nullopt;
		}
		const auto					  counted = seeds.onHand.find(seed->item);
		const std::uint32_t			  onHand = counted != seeds.onHand.end() ? counted->second : unitsInStorage(*world, seed->item);
		const std::vector<SharedSeed> shares = shareSeed(seed->item, onHand);
		const auto its = std::ranges::find_if(shares, [&](const SharedSeed& share) { return share.field->id == field.id; });
		return SeedShare{.onHand = onHand, .squareMeters = its != shares.end() ? its->covered : 0.0};
	}

	std::vector<StripSystem::SharedSeed> StripSystem::shareSeed(std::uint32_t item, std::uint32_t units) const {
		const std::map<EntityID, double> underWay = squareMetersUnderWay();
		std::vector<SharedSeed>			 shares;
		auto							 left = static_cast<double>(units);
		const auto						 cover = [&left](SharedSeed& share, double squareMeters) {
			  const double taken = std::min(left, std::max(squareMeters, 0.0) * share.unitsPerSquareMeter);
			  share.covered += taken / share.unitsPerSquareMeter;
			  left -= taken;
		};
		for (const fields::Field& field : fieldStore->all()) {
			if (const std::optional<CropSeed> seed = seedOf(field.crop); seed.has_value() && seed->item == item) {
				const auto	 found = stripsOf.find(field.entity);
				const bool	 isKnown = found != stripsOf.end() && found->second.isCutOnce;
				const double tilled =
					isKnown ? std::max(squareMetersWorked(field, found->second, underWay) - found->second.sown.squareMeters(), 0.0) : 0.0;
				shares.push_back({.field = &field, .unitsPerSquareMeter = seed->unitsPerSquareMeter, .tilled = tilled});
				cover(shares.back(), tilled);
			}
		}
		for (SharedSeed& share : shares) {
			cover(share, squareMetersUnsown(*share.field) - share.tilled);
		}
		return shares;
	}

	std::uint32_t StripSystem::seedWanted(EntityID field, std::uint32_t item) const {
		const fields::Field* drawn = fieldStore != nullptr ? fieldOf(field) : nullptr;
		const auto			 seed = drawn != nullptr ? seedOf(drawn->crop) : std::nullopt;
		return seed.has_value() && seed->item == item ? seed->unitsFor(squareMetersUnsown(*drawn)) : 0U;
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
			const fields::Field* field = fieldOf(stretch.strip.field);
			if (field != nullptr && fields::axesOf(*field) == stretch.rows && claims(stretch.worker, stretch.strip)) {
				continue;
			}
			worked->end(stretch.strip);
			if (const auto found = stripsOf.find(stretch.strip.field); found != stripsOf.end()) {
				found->second.open.erase(stretch.strip); // it would be offered from where the work began
			}
		}
	}

	// A field removed, or with its rows turned, which makes all its strips others.
	void StripSystem::dropLostFields() {
		for (auto each = stripsOf.begin(); each != stripsOf.end();) {
			const fields::Field* field = fieldOf(each->first);
			if (field != nullptr && fields::axesOf(*field) == each->second.rows) {
				++each;
				continue;
			}
			endGoal(each->second); // whoever has a claim on a strip of it too
			forgetQueued(each->first);
			each = stripsOf.erase(each);
		}
	}

	bool StripSystem::joinGround() {
		if (cutAgainUnderJoined()) {
			return true;
		}
		const std::optional<StripKey> joined = worked->joinEnded(fieldStore->config().strips);
		if (!joined) {
			return false;
		}
		cutAgainUnderJoined();
		// What is left of the strip is cut at once, for the queue can hold a whole field.
		const auto found = stripsOf.find(joined->field);
		if (found != stripsOf.end() && found->second.closed.contains(*joined)) {
			cut(found->second, *joined);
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
			for (const fields::WorkedGround::Joined& each : joined) {
				const auto moved = fields::movedToRows(worked->patches()[each.patch].rows, strips.rows, ringOf(each.box));
				if (!moved) {
					continue;
				}
				const geometry::TreeBox box = fields::boxOf(moved->outer);
				if (std::ranges::none_of(strips.tiles, [&box](const Tile& tile) { return tile.box.meets(box); })) {
					continue;
				}
				for (const StripKey& key : cutterOf(*fieldOf(entity), strips).keysTouching(box)) {
					if (strips.closed.contains(key)) {
						queueCut(key);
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
				found->second.rows = fields::axesOf(field);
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
			strips.open.clear();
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
			if (ground[index].known != seen.isKnown || (seen.isKnown && ground[index].revision != seen.revision)) {
				readTile(field, strips, index, ground[index]);
				--tilesLeft;
			}
		}
	}

	void StripSystem::readTile(const fields::Field& field, FieldStrips& strips, std::size_t index, const TileGround& ground) {
		const fields::StripCutter& cutter = cutterOf(field, strips);
		const fields::StripSize&   size = fieldStore->config().strips;
		Tile&					   tile = strips.tiles[index];
		tile.revision = ground.revision;
		tile.isKnown = ground.known;
		tile.closed.clear();
		if (ground.known) {
			for (const GroundTaken& taken : ground.taken) {
				std::ranges::move(closedBy(taken, field.entity, strips.rows, size), std::back_inserter(tile.closed));
			}
			mergeByKey(tile.closed);
		}

		std::vector<const Tile*> near;
		for (const Tile& each : strips.tiles) {
			if (each.box.meets(widened(tile.box, size))) {
				near.push_back(&each);
			}
		}
		for (const StripKey& key : cutter.keysTouching(tile.box)) {
			bool		  isKnown = true;
			std::uint64_t closed = 0;
			for (const Tile* each : near) {
				if (!liesOver(each->box, key, size)) {
					continue;
				}
				isKnown = isKnown && each->isKnown;
				const auto found = std::ranges::lower_bound(each->closed, key, {}, &fields::ClosedStrip::key);
				closed |= found != each->closed.end() && found->key == key ? found->halfMetres : 0U;
			}
			if (!isKnown) {
				strips.closed.erase(key);
				queue.erase(key);
				if (worked->stretchOn(key) == nullptr) {
					strips.open.erase(key);
				}
				continue;
			}
			const auto [known, isNew] = strips.closed.try_emplace(key, closed);
			if (isNew || known->second != closed) {
				known->second = closed;
				queueCut(key);
			}
		}
	}

	void StripSystem::lookAgain() {
		if (foundInTheWay.empty()) {
			return;
		}
		const FoundClosed next = foundInTheWay.front();
		foundInTheWay.pop_front();
		const FieldStrips& strips = stripsOf.at(next.strip.field);
		const auto		   known = strips.closed.find(next.strip);
		if (known != strips.closed.end() && ((known->second >> next.halfMetre) & 1U) != 0) {
			return; // its tile has been read since, and tells when it is gone
		}
		if (known == strips.closed.end() || isTakenNow(strips.rows, next.strip, next.halfMetre)) {
			foundInTheWay.push_back(next);
		} else {
			queueCut(next.strip);
		}
	}

	void StripSystem::queueCut(const StripKey& key) {
		if (worked->stretchOn(key) == nullptr) {
			queue.insert(key);
		}
	}

	void StripSystem::cutNext() {
		for (std::size_t count = 0; count < stripsCutPerUpdate && !queue.empty(); ++count) {
			const StripKey key = *queue.begin();
			cut(stripsOf.at(key.field), key);
		}
	}

	std::vector<geometry::RegionPolygon> StripSystem::cut(FieldStrips& strips, const StripKey& key) {
		queue.erase(key);
		++stripsCutCount;
		const fields::StripCutter&			 cutter = cutterOf(*fieldOf(key.field), strips);
		std::uint64_t						 closed = strips.closed.at(key);
		for (const FoundClosed& each : foundInTheWay) {
			if (each.strip == key) {
				closed |= std::uint64_t{1} << static_cast<std::uint64_t>(each.halfMetre);
			}
		}
		std::vector<geometry::RegionPolygon> ground = cutter.open(key, closed);
		strips.unworked.set(key, squareMetersOf(closed != 0 ? cutter.open(key) : ground));
		strips.sown.set(key, squareMetersOf(cutter.groundOf(key, fields::GroundState::Sown)));
		if (ground.empty()) {
			strips.open.erase(key);
			return ground;
		}
		const auto [first, last] = endsOf(ground);
		const std::int64_t length = fieldStore->config().strips.lengthMm;
		const std::int64_t start = key.segment * length;
		const Vec2i64	   beforeFirst = first - Vec2i64{fields::kLeastWorkedMm, 0};
		const Vec2i64	   pastLast = last + Vec2i64{fields::kLeastWorkedMm, 0};

		OpenStrip strip{
			.key = key,
			.firstEnd = fields::placeOf(strips.rows, first),
			.lastEnd = fields::placeOf(strips.rows, last),
			.isWorkedToFirst = beforeFirst.x > start && cutter.isWorkedAt(beforeFirst),
			.isWorkedToLast = pastLast.x < start + length && cutter.isWorkedAt(pastLast),
			.squareMeters = static_cast<float>(squareMetersOf(ground)),
		};
		strip.storageMeters = storageMetersFrom(strip);
		strips.open.put(strip);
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
			behind->second.open.measureStorage([this](const OpenStrip& strip) { return storageMetersFrom(strip); });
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
				return each.second.open.isAwaited();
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
				isTurnBegun = !next->second.open.lookOver(*navigation, asks);
				nextLookedAt = next->first + (isTurnBegun ? 0 : 1);
			}
		}
		asks.left = std::min(asks.left, 0) + GroundAsks::kAnUpdate;
	}

	void StripSystem::lookAtSeed() {
		if (--seeds.updatesLeft <= 0 || fieldsCounted != fieldStore->version() || storageCounted != storageVersion) {
			countSeed();
		}
		for (auto& [entity, strips] : stripsOf) {
			strips.mayBegin = false;
		}
		for (const auto& [item, units] : seeds.onHand) {
			for (const SharedSeed& share : shareSeed(item, units)) {
				if (const auto found = stripsOf.find(share.field->entity); found != stripsOf.end()) {
					found->second.mayBegin =
						found->second.isCutOnce && isFieldClear(share.field->entity) &&
						(share.covered - share.tilled) * share.unitsPerSquareMeter > CropSeed::kSlackUnits;
				}
			}
		}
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
				seeds.wanted[seed->item] += seed->unitsFor(squareMetersUnsown(field));
			}
		}
		countInStorage(*world, seeds.onHand);
	}

	void StripSystem::keepGoal(EntityID field, FieldStrips& strips) {
		auto&	   registry = GoalTaskRegistry::Get();
		const bool isHeld = strips.goalId != 0 && registry.getGoal(strips.goalId) != nullptr; // it goes with the field's own
		if (!strips.mayBegin || strips.open.all().empty()) {
			if (isHeld && !isAnyHeld(field, strips.rows.rowMillidegrees)) {
				endGoal(strips);
			}
			return;
		}
		const GoalTask* root = registry.getGoalByDestination(field);
		if (isHeld || root == nullptr || root->type != GoalType::Field) {
			return;
		}
		GoalTask goal;
		goal.type = GoalType::Till;
		goal.owner = GoalOwner::StripSystem;
		goal.destinationEntity = field;
		goal.destinationPosition = root->destinationPosition;
		goal.parentGoalId = root->id;
		goal.status = GoalStatus::Available;
		strips.goalId = registry.createGoal(std::move(goal));
	}

	void StripSystem::endGoal(FieldStrips& strips) {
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
			const auto moved = stretch.isEnded ? fields::movedToRows(stretch.rows, strips.rows, stretch.ground) : std::nullopt;
			return moved.has_value() && liesOver(fields::boxOf(moved->outer), key, fieldStore->config().strips);
		});
	}

	bool StripSystem::isAnyHeld(EntityID field, std::int32_t rowMillidegrees) const {
		if (std::ranges::any_of(worked->stretches(), [&](const fields::Stretch& stretch) {
				return stretch.strip.field == field && stretch.strip.rowMillidegrees == rowMillidegrees;
			})) {
			return true;
		}
		const auto claimsOne = [&](const Task& task) {
			return std::ranges::any_of(task.claims, [&](const Claim& claim) {
				const StripKey* strip = claim.target().stripKey();
				return strip != nullptr && strip->field == field && strip->rowMillidegrees == rowMillidegrees;
			});
		};
		bool isAny = false;
		world->visitEach<Task>([&](EntityID, const Task& task) {
			isAny = claimsOne(task);
			return !isAny;
		});
		// A job waiting for its colonist to dress is claimed by nobody's task.
		if (const auto* decisions = world->tryGetSystem<AIDecisionSystem>()) {
			decisions->visitHeldJobs([&](EntityID, const Task& job) { isAny = isAny || claimsOne(job); });
		}
		return isAny;
	}

	const fields::StripCutter& StripSystem::cutterOf(const fields::Field& field, FieldStrips& strips) {
		if (!strips.cutter) {
			strips.cutter.emplace(field, *worked, fieldStore->config().strips);
		}
		return *strips.cutter;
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
		const auto first = queue.lower_bound({.field = field, .rowMillidegrees = std::numeric_limits<std::int32_t>::min()});
		return first != queue.end() && first->field == field;
	}

	void StripSystem::forgetQueued(EntityID field) {
		std::erase_if(queue, [field](const StripKey& key) { return key.field == field; });
		std::erase_if(foundInTheWay, [field](const FoundClosed& each) { return each.strip.field == field; });
	}

} // namespace ecs
