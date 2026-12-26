#include "GroundPictures.h"

#include <cedar/utils/Log.h>
#include <world/chunk/HoldKind.h>
#include <world/globe/ChunksNear.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <set>
#include <utility>

namespace worldview::globe {

	using world::globe::ChunkGround;
	using world::globe::ChunkLoader;
	using world::globe::GroundChange;
	using world::globe::GroundChangeKind;
	using world::globe::GroundScope;

	namespace {

		// Pictures are made and sent to the graphics card this far ahead of the view, and what it gets to in
		// GroundAsk::kSecondsAhead. A picture needs the ground of every neighbour of its chunk.
		constexpr double kPictureMeters = 60.0;

		// Ground that no picture needs any more stays until it is this far off: past a chunk beside one that shows.
		constexpr double kKeepMeters = 800.0;

		// A place the view may jump to is looked round again when it has moved this far.
		constexpr double kStandByMeters = 10.0;

		// One this near the middle of the view has the ground there held. What is there is kept until it is this far off, and
		// is made after all that the view shows or is about to.
		constexpr double kStandByReachMeters = 1000.0;
		constexpr double kStandByKeepMeters = 100.0;
		constexpr double kStandByRankMeters = 5000.0;

		// Beside a pole, east and west turn the view about it, through all that is as near the pole as its corners. This is how
		// far those can be, or 0 for a view without a pole in it. It changes only with the zoom: a hold whose reach changed is
		// looked for again.
		double turnMeters(const GroundCamera& camera) {
			const glm::dvec3 pole{0.0, 0.0, std::copysign(1.0, camera.directionAt({0.0, 0.0}).z)};
			const glm::dvec2 half = camera.viewport() / (2.0 * camera.pixelsPerMeter());
			const glm::dvec2 at = glm::abs(camera.metersTo(pole));
			return at.x < half.x && at.y < half.y ? std::hypot(half.x, 2.0 * half.y) : 0.0;
		}

		std::vector<geometry::globe::Place> cornersOf(const geometry::globe::Planet& planet, const GroundCamera& camera) {
			const glm::dvec2					half = camera.viewport() / (2.0 * camera.pixelsPerMeter());
			std::vector<geometry::globe::Place> out;
			for (const glm::dvec2& corner : {glm::dvec2(-1.0, -1.0), glm::dvec2(1.0, -1.0), glm::dvec2(1.0, 1.0), glm::dvec2(-1.0, 1.0)}) {
				out.push_back(geometry::globe::placeToward(planet, camera.directionAt(corner * half)));
			}
			return out;
		}

	} // namespace

	GroundPictures::GroundPictures(GroundPicturesArgs args)
		: keeper(args.keeper),
		  make(std::move(args.make)),
		  changes(keeper.subscribe(GroundScope::All)),
		  letGoOf(keeper.jobs()) {}

	GroundPictures::~GroundPictures() {
		for (auto& [name, making] : made) {
			letGoOf.add(std::move(making.job));
		}
		if (view) {
			keeper.release(*view);
		}
		for (StandBy& place : standing) {
			letGo(place);
		}
	}

	void GroundPictures::letGo(StandBy& place) {
		if (place.hold) {
			keeper.release(*std::exchange(place.hold, std::nullopt));
		}
	}

	bool GroundPictures::shows(ChunkName name) const {
		if (!canShow.lasting) {
			return true;
		}
		auto found = showing.find(name);
		if (found == showing.end()) {
			const geometry::globe::SpaceBox box = keeper.loader().boxOf(name);
			found = showing.emplace(name, Showing{.box = box, .isLasting = canShow.lasting(box)}).first;
		}
		return found->second.isLasting || (canShow.passing && canShow.passing(found->second.box));
	}

	void GroundPictures::look(const GroundCamera& camera, const glm::dvec2& metersPerSecond, CanShow show) {
		if (show.version != canShow.version) {
			showing.clear();
		}
		canShow = std::move(show);
		corners = cornersOf(keeper.chunks().mesh().planet(), camera);
		looking = camera;
		speed = metersPerSecond;
		pictureMeters = std::max(kPictureMeters, turnMeters(camera));
		world::globe::GroundAsk ask{
			.kind = world::HoldKind::View,
			.outline = corners,
			.takeMeters = pictureMeters,
			.keepMeters = kKeepMeters + pictureMeters,
			.metersPerSecond = metersPerSecond,
			.wants = {},
			.withNeighbours = true,
		};
		if (canShow.lasting) {
			ask.wants = [this](ChunkName name) {
				return shows(name);
			};
		}
		if (view) {
			keeper.move(*view, std::move(ask));
		} else {
			view = keeper.hold(std::move(ask));
		}
	}

	void GroundPictures::standBy(std::span<const geometry::globe::Place> places) {
		if (!looking) {
			return;
		}
		const geometry::globe::Planet& planet = keeper.chunks().mesh().planet();
		const geometry::globe::Place   middle = geometry::globe::placeToward(planet, looking->up());
		const glm::dvec2			   half = looking->viewport() / (2.0 * looking->pixelsPerMeter());
		const bool					   isResized = half != std::exchange(standingHalfMeters, half);
		const bool					   isSeenAnew = canShow.version != std::exchange(standingVersion, canShow.version);
		while (standing.size() > places.size()) {
			letGo(standing.back());
			standing.pop_back();
		}
		for (std::size_t i = 0; i < places.size(); ++i) {
			const bool isNew = i == standing.size();
			if (isNew) {
				standing.push_back({.place = places[i], .chunks = {}, .hold = {}});
			}
			StandBy&   place = standing[i];
			const bool isMoved =
				isNew || isResized || geometry::globe::groundDistanceMeters(planet, place.place, places[i]) > kStandByMeters;
			const bool isNear = geometry::globe::groundDistanceMeters(planet, middle, places[i]) <= kStandByReachMeters;
			if (!isNear) {
				letGo(place);
			}
			if (!isMoved && !(isNear && (isSeenAnew || !place.hold))) {
				continue;
			}
			if (isMoved) {
				place.place = places[i];
			}
			++looks;
			const GroundCamera there(
				{.above = glm::dvec3(geometry::globe::directionOf(place.place)),
				 .radiusMeters = looking->radiusMeters(),
				 .pixelsPerMeter = looking->pixelsPerMeter(),
				 .viewport = looking->viewport()}
			);
			const std::vector<geometry::globe::Place> outline = cornersOf(planet, there);
			place.chunks.clear();
			for (const world::globe::ChunkNear& chunk : keeper.loader().near(outline, kStandByMeters)) {
				place.chunks.push_back(chunk.name);
			}
			if (!isNear) {
				continue;
			}
			world::globe::GroundAsk ask{
				.kind = world::HoldKind::View,
				.outline = outline,
				.takeMeters = kStandByMeters,
				.keepMeters = kStandByKeepMeters,
				.wants = [this](ChunkName name) { return shows(name); },
				.withNeighbours = true,
				.canWait = true,
				.rankMeters = kStandByRankMeters,
			};
			if (place.hold) {
				keeper.move(*place.hold, std::move(ask));
			} else {
				place.hold = keeper.hold(std::move(ask));
			}
		}
	}

	void GroundPictures::update() {
		if (corners.empty()) {
			return;
		}
		const auto near = keeper.loader().near(
			corners, pictureMeters, {.meters = speed * world::globe::GroundAsk::kSecondsAhead, .marginMeters = kPictureMeters}
		);
		// What it shows, before what it is about to.
		wanted.clear();
		for (const bool isShown : {true, false}) {
			for (const world::globe::ChunkNear& chunk : near) {
				if ((chunk.meters == 0.0) == isShown && shows(chunk.name)) {
					wanted.push_back(chunk.name);
				}
			}
		}
		const auto isWanted = [this](ChunkName name) {
			return std::ranges::find(wanted, name) != wanted.end();
		};
		const std::size_t looked = wanted.size();
		for (const StandBy& place : standing) {
			for (const ChunkName& name : place.chunks) {
				if (!isWanted(name) && shows(name)) {
					wanted.push_back(name);
				}
			}
		}
		std::erase_if(made, [&](auto& entry) {
			if (isWanted(entry.first)) {
				return false;
			}
			letGoOf.add(std::move(entry.second.job));
			return true;
		});
		std::erase_if(failed, [&](const auto& entry) { return !isWanted(entry.first); });
		for (const GroundChange& change : changes->take()) {
			if (change.kind != GroundChangeKind::Remade) {
				continue;
			}
			std::vector<ChunkName> drawnFrom = keeper.chunks().neighbours(change.name);
			drawnFrom.push_back(change.name);
			for (const ChunkName& name : drawnFrom) {
				if (const auto found = made.find(name); found != made.end()) {
					letGoOf.add(std::move(found->second.job));
					found->second = {.job = {}, .picture = std::move(found->second.picture), .next = nullptr};
					failed.erase(name);
				}
			}
		}
		letGoOf.freeDone();
		for (auto& [name, making] : made) {
			takeFinished(name, making);
		}
		for (std::size_t i = 0; i < wanted.size(); ++i) {
			askFor(wanted[i], i >= looked);
		}
		showNext();
	}

	void GroundPictures::takeFinished(ChunkName name, Making& making) {
		making.updatesToWait = std::max(0, making.updatesToWait - 1);
		if (!making.job.valid() || !making.job.done()) {
			return;
		}
		try {
			making.next = making.job.take();
			failed.erase(name);
		} catch (const std::exception& error) {
			++making.attempts;
			making.isAskedFor = making.attempts == ChunkLoader::kAttempts;
			making.updatesToWait = ChunkLoader::updatesToNextTry(making.attempts);
			LOG_ERROR(World, "Chunk %d, %d can't be drawn, attempt %d: %s", name.band, name.number, making.attempts, error.what());
			failed[name] = error.what();
		}
		making.job = {};
	}

	void GroundPictures::showNext() {
		std::set<ChunkName> old;
		bool				hasNext = false;
		for (const auto& [name, making] : made) {
			hasNext = hasNext || making.next != nullptr;
			if (making.isBeingRemade()) {
				old.insert(name);
			}
		}
		if (!hasNext) {
			return;
		}
		old = keeper.chunks().reachedFrom(std::move(old), [this](ChunkName name) {
			const auto found = made.find(name);
			return found != made.end() && found->second.picture != nullptr && found->second.next != nullptr;
		});
		for (auto& [name, making] : made) {
			// A first one goes over bare ground, so it waits for nothing.
			if (making.next != nullptr && !old.contains(name)) {
				making.picture = std::exchange(making.next, nullptr);
			}
		}
	}

	void GroundPictures::askFor(ChunkName name, bool canWait) {
		const auto found = made.find(name);
		const bool isAsked = found != made.end() && (found->second.isAskedFor || found->second.updatesToWait > 0);
		// One standing by that the view has come to goes in the queue with the view's.
		if (isAsked && (canWait || !found->second.canWait || !found->second.job.valid())) {
			return;
		}
		std::vector<std::shared_ptr<const ChunkGround>> grounds{keeper.ground(name, GroundScope::All)};
		if (grounds.front() == nullptr) {
			return;
		}
		for (const ChunkName& beside : keeper.chunks().neighbours(name)) {
			grounds.push_back(keeper.ground(beside, GroundScope::All));
			if (grounds.back() == nullptr) {
				return;
			}
		}
		// Only now, as without the ground there is no asking anew.
		if (isAsked && !keeper.jobs().cancel(found->second.job)) {
			return;
		}
		Making& making = made[name];
		making.isAskedFor = true;
		making.canWait = canWait;
		making.job = keeper.jobs().submit<Picture>(
			canWait ? world::ChunkJobPriority::Hold : world::ChunkJobPriority::View, [make = make, grounds = std::move(grounds)] {
				std::vector<const ChunkGround*> beside;
				for (std::size_t i = 1; i < grounds.size(); ++i) {
					beside.push_back(grounds[i].get());
				}
				return std::make_shared<const ChunkPicture>(make(*grounds.front(), beside));
			}
		);
	}

	std::vector<world::globe::ChunkName> GroundPictures::inView(const GroundCamera& camera) const {
		std::vector<ChunkName> out;
		for (const world::globe::ChunkNear& chunk : keeper.loader().near(cornersOf(keeper.chunks().mesh().planet(), camera), 0.0)) {
			if (shows(chunk.name)) {
				out.push_back(chunk.name);
			}
		}
		return out;
	}

	std::vector<GroundPictures::Picture> GroundPictures::of(std::span<const ChunkName> names) const {
		std::vector<Picture> out;
		for (const ChunkName& name : names) {
			if (const auto found = made.find(name); found != made.end() && found->second.picture != nullptr) {
				out.push_back(found->second.picture);
			}
		}
		return out;
	}

} // namespace worldview::globe
