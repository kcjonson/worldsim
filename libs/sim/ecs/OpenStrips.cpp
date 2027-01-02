#include "OpenStrips.h"

#include "systems/NavigationSystem.h"

#include <core/IntegerDivision.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <utility>

namespace ecs {

	namespace {

		// Strips are some 1 m across and 10 m long, so blocks are about as wide as they are long.
		constexpr std::int64_t kBandsInBlock = 10;

	} // namespace

	const OpenStrip* OpenStrips::find(const fields::StripKey& key) const {
		const auto found = std::ranges::lower_bound(strips, key, {}, &OpenStrip::key);
		return found != strips.end() && found->key == key ? &*found : nullptr;
	}

	void OpenStrips::put(const OpenStrip& strip) {
		const auto place = std::ranges::lower_bound(strips, strip.key, {}, &OpenStrip::key);
		const auto at = static_cast<std::uint32_t>(place - strips.begin());
		Block*	   block = nullptr;
		if (place != strips.end() && place->key == strip.key) {
			forgetGround(at);
			*place = strip;
			block = &blockOf(strip.key);
		} else {
			strips.insert(place, strip);
			endGrounds.insert(endGrounds.begin() + at, Ends{});
			for (Block& each : inBlocks) {
				for (std::uint32_t& index : each.strips) {
					index += index >= at ? 1U : 0U;
				}
			}
			block = &blockOf(strip.key);
			block->strips.insert(std::ranges::lower_bound(block->strips, at), at);
		}
		measure(*block);
		++changes;
	}

	void OpenStrips::erase(const fields::StripKey& key) {
		const auto place = std::ranges::lower_bound(strips, key, {}, &OpenStrip::key);
		if (place == strips.end() || place->key != key) {
			return;
		}
		const auto at = static_cast<std::uint32_t>(place - strips.begin());
		forgetGround(at);
		strips.erase(place);
		endGrounds.erase(endGrounds.begin() + at);
		Block& block = blockOf(key);
		std::erase(block.strips, at);
		for (Block& each : inBlocks) {
			for (std::uint32_t& index : each.strips) {
				index -= index > at ? 1U : 0U;
			}
		}
		if (block.strips.empty()) {
			inBlocks.erase(inBlocks.begin() + (&block - inBlocks.data()));
		} else {
			measure(block);
		}
		++changes;
	}

	void OpenStrips::clear() {
		strips.clear();
		inBlocks.clear();
		endGrounds.clear();
		groundsFound.clear();
		endsAsked = 0;
		++changes;
	}

	void OpenStrips::erasePatch(std::uint32_t patch) {
		std::vector<OpenStrip> kept;
		std::vector<Ends>	   keptGrounds;
		for (std::size_t index = 0; index < strips.size(); ++index) {
			if (strips[index].key.patch == patch) {
				forgetGround(index);
			} else {
				kept.push_back(strips[index]);
				keptGrounds.push_back(endGrounds[index]);
			}
		}
		if (kept.size() == strips.size()) {
			return;
		}
		strips = std::move(kept);
		endGrounds = std::move(keptGrounds);
		inBlocks.clear();
		for (std::size_t index = 0; index < strips.size(); ++index) {
			blockOf(strips[index].key).strips.push_back(static_cast<std::uint32_t>(index));
		}
		std::ranges::for_each(inBlocks, [this](Block& block) { measure(block); });
		++changes;
	}

	void OpenStrips::setPastRipe(std::uint32_t patch, bool isPastRipe) {
		for (Block& block : inBlocks) {
			bool isOfPatch = false;
			for (const std::uint32_t index : block.strips) {
				if (OpenStrip& strip = strips[index]; strip.key.patch == patch) {
					strip.isPastRipe = isPastRipe;
					isOfPatch = true;
				}
			}
			if (isOfPatch) {
				measure(block);
			}
		}
		++changes;
	}

	OpenStrips::Block& OpenStrips::blockOf(const fields::StripKey& key) {
		const std::pair wanted(geometry::floorDiv(key.band, kBandsInBlock), std::int32_t{key.segment});
		const auto		place =
			std::ranges::lower_bound(inBlocks, wanted, {}, [](const Block& block) { return std::pair(block.bands, block.segment); });
		if (place != inBlocks.end() && std::pair(place->bands, place->segment) == wanted) {
			return *place;
		}
		return *inBlocks.insert(place, Block{.bands = wanted.first, .segment = wanted.second});
	}

	void OpenStrips::measure(Block& block) const {
		// Past what rounding can take off a distance across the planet.
		constexpr double kRoundingMeters = 0.001;

		const OpenStrip&		first = strips[block.strips.front()];
		const world::WorldPoint middle = world::lerp(first.firstEnd, strips[block.strips.back()].lastEnd, 0.5);
		block.atBest = first;
		block.atBest.firstEnd = middle;
		block.atBest.lastEnd = middle;
		block.radiusMeters = 0.0;
		for (const std::uint32_t index : block.strips) {
			const OpenStrip& strip = strips[index];
			block.radiusMeters =
				std::max({block.radiusMeters, world::distanceMeters(middle, strip.firstEnd), world::distanceMeters(middle, strip.lastEnd)});
			block.atBest.squareMeters = std::max(block.atBest.squareMeters, strip.squareMeters);
			block.atBest.storageMeters = std::min(block.atBest.storageMeters, strip.storageMeters);
			block.atBest.isPastRipe = block.atBest.isPastRipe || strip.isPastRipe;
		}
		block.radiusMeters += kRoundingMeters;
	}

	void OpenStrips::forgetGround(std::size_t strip) {
		for (std::optional<Ground>& ground : endGrounds[strip]) {
			if (!ground.has_value()) {
				continue;
			}
			const auto counted = std::ranges::find(groundsFound, *ground, &std::pair<Ground, std::size_t>::first);
			if (--counted->second == 0) {
				groundsFound.erase(counted);
			}
			--endsAsked;
			ground.reset();
		}
	}

	void OpenStrips::keepGrounds(const NavigationSystem& navigation) {
		const std::uint64_t epoch = navigation.labelsEpoch();
		if (epoch == groundEpoch) {
			return;
		}
		groundEpoch = epoch;
		std::ranges::fill(endGrounds, Ends{});
		groundsFound.clear();
		endsAsked = 0;
		awaitedFrom.clear();
	}

	const OpenStrips::Ground* OpenStrips::groundAt(std::size_t strip, std::size_t end) const {
		const std::optional<Ground>& ground = endGrounds[strip][end];
		return ground.has_value() ? &*ground : nullptr;
	}

	const OpenStrips::Ground&
	OpenStrips::askGround(std::size_t strip, std::size_t end, const NavigationSystem& navigation, GroundAsks& asks) {
		std::optional<Ground>& ground = endGrounds[strip][end];
		if (!ground.has_value()) {
			const world::WorldPoint				place = end == 0 ? strips[strip].firstEnd : strips[strip].lastEnd;
			const geometry::nav::ComponentLabel label = navigation.componentAt(place);
			ground = Ground{.label = label, .isOnMesh = label != geometry::nav::kNoComponent || navigation.isOnMesh(place)};
			--asks.left;
			++endsAsked;
			const auto counted = std::ranges::find(groundsFound, *ground, &std::pair<Ground, std::size_t>::first);
			if (counted != groundsFound.end()) {
				++counted->second;
			} else {
				groundsFound.emplace_back(*ground, 1U);
			}
		}
		return *ground;
	}

	bool OpenStrips::isOffMesh(const fields::StripKey& key) const {
		const OpenStrip* strip = find(key);
		return strip != nullptr && std::ranges::all_of(endGrounds[static_cast<std::size_t>(strip - strips.data())], [](const auto& ground) {
				   return ground.has_value() && !ground->isOnMesh;
			   });
	}

	bool OpenStrips::isAnyJoinedTo(geometry::nav::ComponentLabel his) const {
		return std::ranges::any_of(groundsFound, [his](const auto& counted) { return counted.first.isJoinedTo(his); });
	}

	void OpenStrips::awaitLook(geometry::nav::ComponentLabel his) {
		isLookAwaited = true;
		if (!isAwaitedFrom(his)) {
			awaitedFrom.push_back(his);
		}
	}

	bool OpenStrips::isAwaitedFrom(geometry::nav::ComponentLabel his) const {
		return std::ranges::find(awaitedFrom, his) != awaitedFrom.end();
	}

	bool OpenStrips::lookOver(const NavigationSystem& navigation, GroundAsks& asks) {
		keepGrounds(navigation);
		for (std::size_t strip = 0; strip < strips.size() && !isLookedOver(); ++strip) {
			for (std::size_t end = 0; end < 2; ++end) {
				if (groundAt(strip, end) != nullptr) {
					continue;
				}
				if (asks.left <= 0) {
					return false;
				}
				askGround(strip, end, navigation, asks);
			}
		}
		isLookAwaited = false;
		awaitedFrom.clear();
		return true;
	}

} // namespace ecs
