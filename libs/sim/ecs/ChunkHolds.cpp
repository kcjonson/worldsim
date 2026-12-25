#include "ChunkHolds.h"

#include "World.h"
#include "components/Location.h"

#include <world/chunk/HoldKind.h>
#include <world/coordinates/Frame.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace ecs {

	world::globe::GroundAsk ChunkHolds::askOf(const Holder& holder) {
		world::globe::GroundAsk ask{.kind = holder.kind, .outline = {holder.at.place()}};
		if (!holder.footprint.has_value()) {
			ask.takeMeters = world::moverNearRange(holder.rangeMeters);
			ask.keepMeters = world::moverFarRange(holder.rangeMeters);
			return ask;
		}
		const Footprint&   box = *holder.footprint;
		const world::Frame frame = world::Frame::at(holder.at);
		if (box.lower != box.upper) {
			ask.outline = {
				frame.point(box.lower).place(),
				frame.point(glm::vec2(box.upper.x, box.lower.y)).place(),
				frame.point(box.upper).place(),
				frame.point(glm::vec2(box.lower.x, box.upper.y)).place(),
			};
		}
		ask.takeMeters = box.marginMeters;
		ask.keepMeters = box.marginMeters;
		return ask;
	}

	void ChunkHolds::ask(Holder& holder) {
		if (ground == nullptr) {
			return;
		}
		if (holder.hold.has_value()) {
			ground->move(*holder.hold, askOf(holder));
		} else {
			holder.hold = ground->hold(askOf(holder));
		}
	}

	ChunkHolds::ChunkHolds(ChunkHolds&& other) noexcept
		: slotOfIndex(std::move(other.slotOfIndex)),
		  holders(std::move(other.holders)),
		  ground(std::exchange(other.ground, nullptr)) {}

	ChunkHolds& ChunkHolds::operator=(ChunkHolds&& other) noexcept {
		if (this != &other) {
			releaseAll();
			slotOfIndex = std::move(other.slotOfIndex);
			holders = std::move(other.holders);
			ground = std::exchange(other.ground, nullptr);
		}
		return *this;
	}

	ChunkHolds::~ChunkHolds() { releaseAll(); }

	void ChunkHolds::releaseAll() {
		for (Holder& holder : holders) {
			if (holder.hold.has_value()) {
				ground->release(*holder.hold);
				holder.hold.reset();
			}
		}
	}

	void ChunkHolds::attach(world::globe::GroundKeeper* to) {
		if (to == ground) {
			return;
		}
		releaseAll();
		ground = to;
		for (Holder& holder : holders) {
			ask(holder);
		}
	}

	const ChunkHolds::Holder* ChunkHolds::find(EntityID entity) const {
		const uint32_t index = getIndex(entity);
		if (index >= slotOfIndex.size() || slotOfIndex[index] == 0) {
			return nullptr;
		}
		const Holder& holder = holders[slotOfIndex[index] - 1];
		return holder.entity == entity ? &holder : nullptr;
	}

	ChunkHolds::Holder* ChunkHolds::find(EntityID entity) {
		return const_cast<Holder*>(std::as_const(*this).find(entity));
	}

	void ChunkHolds::holdAsMover(EntityID entity, world::WorldPoint at, float rangeMeters) {
		Holder* holder = find(entity);
		if (holder == nullptr) {
			holder = &add(entity, world::HoldKind::Mover);
		}
		assert(!holder->footprint.has_value() && "a footprint holder registered as a mover");
		holder->rangeMeters = rangeMeters;
		holder->at = at;
		ask(*holder);
	}

	ChunkHolds::Holder& ChunkHolds::add(EntityID entity, world::HoldKind kind) {
		const uint32_t index = getIndex(entity);
		if (index >= slotOfIndex.size()) {
			slotOfIndex.resize(index + 1, 0);
		}
		// A destroyed entity's index reused by a new one: the old holder was released when it was destroyed.
		holders.push_back({.entity = entity, .kind = kind});
		slotOfIndex[index] = static_cast<uint32_t>(holders.size());
		return holders.back();
	}

	void ChunkHolds::holdFootprint(EntityID entity, world::HoldKind kind, world::WorldPoint at, const Footprint& footprint) {
		Holder* holder = find(entity);
		if (holder == nullptr) {
			holder = &add(entity, kind);
		}
		holder->footprint = footprint;
		holder->at = at;
		if (holder->kind == kind) {
			ask(*holder);
			return;
		}
		// Taken under the new kind before the old gives them back, so a chunk held under both never unloads between.
		const std::optional<world::globe::GroundKeeper::HoldId> before = std::exchange(holder->hold, std::nullopt);
		holder->kind = kind;
		ask(*holder);
		if (before.has_value()) {
			ground->release(*before);
		}
	}

	void ChunkHolds::moved(EntityID entity, world::WorldPoint at) {
		if (Holder* holder = find(entity); holder != nullptr && holder->at != at) {
			holder->at = at;
			ask(*holder);
		}
	}

	void ChunkHolds::release(EntityID entity) {
		const Holder* holder = find(entity);
		if (holder == nullptr) {
			return;
		}
		if (holder->hold.has_value()) {
			ground->release(*holder->hold);
		}
		const uint32_t slot = slotOfIndex[getIndex(entity)];
		slotOfIndex[getIndex(entity)] = 0;
		if (slot != holders.size()) {
			holders[slot - 1] = std::move(holders.back());
			slotOfIndex[getIndex(holders[slot - 1].entity)] = slot;
		}
		holders.pop_back();
	}

	std::vector<EntityID> ChunkHolds::strayHolders(const World& world) const {
		std::vector<EntityID> stray;
		for (const Holder& holder : holders) {
			const Location* location = world.getComponent<Location>(holder.entity);
			if (location == nullptr || location->point != holder.at) {
				stray.push_back(holder.entity);
				continue;
			}
			if (holder.footprint.has_value()) {
				const ChunkHolder* component = world.getComponent<ChunkHolder>(holder.entity);
				const bool written = component != nullptr && component->kind == holder.kind && component->footprint == *holder.footprint;
				if (!written) {
					stray.push_back(holder.entity);
				}
			}
		}
		world.visitEach<ChunkHolder>([&](EntityID entity, const ChunkHolder&) {
			const Holder* holder = find(entity);
			if (holder == nullptr || !holder->footprint.has_value()) {
				stray.push_back(entity);
			}
			return true;
		});
		return stray;
	}

} // namespace ecs
