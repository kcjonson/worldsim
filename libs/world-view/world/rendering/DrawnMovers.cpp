#include "DrawnMovers.h"

#include <assets/AssetRegistry.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Transform.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace worldview {

	namespace {

		// Further than its speed takes it by more than this, a mover was put there: two bodies pushing apart move one by
		// less.
		constexpr double kJumpSlackMeters = 0.25;

		/// The turn `share` of the way from one to the other, the short way round, wrapped to [-pi, pi].
		float blendedTurn(float from, float to, float share) {
			constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
			return std::remainder(from + std::remainder(to - from, kFullTurn) * share, kFullTurn);
		}

		std::optional<DrawnMover::Load> loadOf(const ecs::World& world, ecs::EntityID entity) {
			const auto* inventory = world.getComponent<ecs::Inventory>(entity);
			if (inventory == nullptr) {
				return std::nullopt;
			}
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			if (inventory->carryingPackagedEntity.has_value()) {
				const auto* packaged = world.getComponent<ecs::Appearance>(*inventory->carryingPackagedEntity);
				if (packaged == nullptr) {
					return std::nullopt;
				}
				return DrawnMover::Load{.crate = *inventory->carryingPackagedEntity, .defNameId = registry.getDefNameId(packaged->defName)};
			}
			const std::optional<ecs::ItemStack>& left = inventory->leftHand;
			const std::optional<ecs::ItemStack>& right = inventory->rightHand;
			if (!left.has_value() || !right.has_value() || left->defName != right->defName) {
				return std::nullopt;
			}
			return DrawnMover::Load{
				.defNameId = registry.getDefNameId(left->defName), .quantity = left->quantity, .uniqueItem = left->uniqueItem
			};
		}

		DrawnMover moverNow(const ecs::World& world, ecs::EntityID entity, const world::WorldPoint& place) {
			const auto* rotation = world.getComponent<ecs::Rotation>(entity);
			const auto* velocity = world.getComponent<ecs::Velocity>(entity);
			const auto* facing = world.getComponent<ecs::FacingDirection>(entity);
			return {
				.place = place,
				.headingRadians = rotation != nullptr ? rotation->radians : 0.0F,
				.speed = velocity != nullptr ? glm::length(velocity->value) : 0.0F,
				.facing = facing != nullptr ? std::optional(facing->direction) : std::nullopt,
				.pose = ecs::creaturePose(world, entity),
				.load = loadOf(world, entity),
			};
		}

	} // namespace

	void DrawnMovers::record(ecs::World& world, double seconds) {
		// The poses kept view definitions, which are gone with the registry's.
		if (const uint64_t loaded = assets::AssetRegistry::Get().generation(); loaded != registryGeneration) {
			histories.clear();
			registryGeneration = loaded;
		}
		clock += seconds;
		++recording;
		for (auto [entity, body, location] : world.view<ecs::AgentRadius, ecs::Location>()) {
			History& history = histories[entity];
			const DrawnMover now = moverNow(world, entity, location.point);
			history.add(now, clock);
			history.recording = recording;
			if (now.load.has_value() && now.load->crate != ecs::kInvalidEntity && std::ranges::find(crateCarriers, entity) == crateCarriers.end()) {
				crateCarriers.push_back(entity);
			}
		}
		std::erase_if(histories, [this](const auto& entry) { return entry.second.recording != recording; });
		std::erase_if(crateCarriers, [this](ecs::EntityID carrier) {
			const auto found = histories.find(carrier);
			return found == histories.end() || !found->second.hasCrate();
		});
		findCarried();
	}

	void DrawnMovers::showAt(double seconds) {
		shownSeconds = seconds;
		findCarried();
	}

	bool DrawnMovers::carries(ecs::EntityID crate) const {
		return std::ranges::binary_search(carried, crate);
	}

	void DrawnMovers::findCarried() {
		carried.clear();
		for (const ecs::EntityID carrier : crateCarriers) {
			const std::optional<DrawnMover> mover = shown(carrier);
			if (mover.has_value() && mover->load.has_value() && mover->load->crate != ecs::kInvalidEntity) {
				carried.push_back(mover->load->crate);
			}
		}
		std::ranges::sort(carried);
	}

	bool DrawnMovers::History::hasCrate() const {
		for (std::size_t steps = 0; steps < count; ++steps) {
			const std::optional<DrawnMover::Load>& load = back(steps).mover.load;
			if (load.has_value() && load->crate != ecs::kInvalidEntity) {
				return true;
			}
		}
		return false;
	}

	void DrawnMovers::History::add(const DrawnMover& mover, double seconds) {
		if (count == 0) {
			records[newest] = {.mover = mover, .seconds = seconds};
			count = 1;
			return;
		}
		const Record& last = back(0);
		const bool	  jumped = isJump(last.mover, mover, seconds - last.seconds);
		if (seconds > last.seconds) {
			newest = (newest + 1) % kRecordsKept;
			count = std::min(count + 1, kRecordsKept);
			records[newest] = {.mover = mover, .seconds = seconds, .jumped = jumped};
		} else {
			// Moved by hand in a pause, by more than the slack: he shows there at once.
			if (world::distanceMeters(last.mover.place, mover.place) > kJumpSlackMeters) {
				count = 1;
			}
			records[newest] = {.mover = mover, .seconds = seconds, .jumped = jumped || last.jumped};
		}
	}

	bool DrawnMovers::isJump(const DrawnMover& before, const DrawnMover& after, double seconds) {
		if (before.pose.point != after.pose.point) {
			return true;
		}
		const double walked = static_cast<double>(std::max(before.speed, after.speed)) * seconds;
		return world::distanceMeters(before.place, after.place) > walked + kJumpSlackMeters;
	}

	DrawnMover DrawnMovers::between(const Record& earlier, const Record& later, double seconds) {
		DrawnMover mover = earlier.mover;
		if (later.jumped) {
			return mover;
		}
		const double share = (seconds - earlier.seconds) / (later.seconds - earlier.seconds);
		const auto	 turnShare = static_cast<float>(share);
		mover.place = world::lerp(earlier.mover.place, later.mover.place, share);
		mover.headingRadians = blendedTurn(earlier.mover.headingRadians, later.mover.headingRadians, turnShare);
		if (mover.pose.turnRadians.has_value() && later.mover.pose.turnRadians.has_value()) {
			mover.pose.turnRadians = blendedTurn(*mover.pose.turnRadians, *later.mover.pose.turnRadians, turnShare);
		}
		// The later update is the one that walked it from the earlier place to its own.
		mover.speed = later.mover.speed;
		mover.facing = later.mover.facing;
		return mover;
	}

	std::optional<DrawnMover> DrawnMovers::at(ecs::EntityID entity, double seconds) const {
		const auto found = histories.find(entity);
		if (found == histories.end()) {
			return std::nullopt;
		}
		const History& history = found->second;
		if (seconds >= history.back(0).seconds) {
			return history.back(0).mover;
		}
		for (std::size_t steps = 1; steps < history.size(); ++steps) {
			if (seconds >= history.back(steps).seconds) {
				return between(history.back(steps), history.back(steps - 1), seconds);
			}
		}
		return history.back(history.size() - 1).mover;
	}

} // namespace worldview
