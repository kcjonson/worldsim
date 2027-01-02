#include "GroundKeeper.h"

#include "ShorePoints.h"

#include <algorithm>
#include <limits>

namespace world::globe {

	using geometry::globe::Place;

	GroundKeeper::GroundKeeper(GroundKeeperArgs args)
		: loading(
			  args.chunks,
			  [chunks = args.chunks, make = std::move(args.make), field = args.field](ChunkName name) {
				  return std::make_shared<const KeptGround>(*chunks, make(name), field);
			  },
			  args.workers
		  ) {}

	bool GroundKeeper::Known::isIn(GroundScope scope) const {
		switch (scope) {
			case GroundScope::Simulation:
				return isSimulated;
			case GroundScope::Movers:
				return isNearMover;
			case GroundScope::View:
				return isViewed;
			case GroundScope::All:
				return version != 0;
		}
		return false;
	}

	void GroundKeeper::update() {
		learn(loading.update());
	}

	void GroundKeeper::finish() {
		loading.finish();
		update();
	}

	void GroundKeeper::learn(const ChunkLoader::News& news) {
		std::vector<ChunkName> names;
		for (const std::vector<ChunkName>* some : {&news.dropped, &news.made, &news.remade, &news.regarded}) {
			names.insert(names.end(), some->begin(), some->end());
		}
		std::ranges::sort(names);
		names.erase(std::unique(names.begin(), names.end()), names.end());

		struct Change {
			ChunkName name;
			Known	  before;
			Known	  now;
		};
		std::vector<Change>								changes;
		std::vector<std::shared_ptr<const ChunkGround>> spent;
		for (const ChunkName& name : names) {
			Change	   change{.name = name};
			const auto found = known.find(name);
			if (found != known.end()) {
				change.before = found->second;
			}
			Known& now = change.now;
			if (auto ground = loading.ground(name)) {
				now.ground = std::static_pointer_cast<const KeptGround>(std::move(ground)); // the loader has only what `make` gave it
				now.version = loading.version(name);
				now.isPlaced = change.before.isPlaced && now.version == change.before.version;
				now.isViewed = loading.isHeldBy(name, HoldKind::View);
				now.isSimulated = loading.isHeldByOtherThan(name, HoldKind::View);
				now.isNearMover = loading.isHeldBy(name, HoldKind::Mover);
				known[name] = now;
			} else if (found != known.end()) {
				known.erase(found);
			}
			if (change.before.ground != nullptr && change.before.ground != now.ground) {
				spent.push_back(std::move(change.before.ground));
			}
			changes.push_back(std::move(change));
		}

		std::erase_if(readers, [](const Reader& reader) { return reader.changes.expired(); });
		for (const bool isDropping : {true, false}) {
			for (const Change& change : changes) {
				tell(change.name, change.before, change.now, isDropping);
			}
		}
		loading.free(std::move(spent));
	}

	void GroundKeeper::tell(ChunkName name, const Known& before, const Known& now, bool isDropping) {
		for (const Reader& reader : readers) {
			const bool was = before.isIn(reader.scope);
			const bool is = now.isIn(reader.scope);
			const auto changes = reader.changes.lock();
			if (changes == nullptr || isDropping != (was && !is)) {
				continue;
			}
			if (isDropping) {
				changes->changes.push_back({name, GroundChangeKind::Dropped});
			} else if (is && !was) {
				changes->changes.push_back({name, GroundChangeKind::Ready});
				if (now.isPlaced) {
					changes->changes.push_back({name, GroundChangeKind::Placed});
				}
			} else if (is && now.version != before.version) {
				changes->changes.push_back({name, GroundChangeKind::Remade});
			}
		}
	}

	std::shared_ptr<GroundChanges> GroundKeeper::subscribe(GroundScope scope) {
		auto out = std::make_shared<GroundChanges>();
		for (const GroundChangeKind kind : {GroundChangeKind::Ready, GroundChangeKind::Placed}) {
			for (const auto& [name, chunk] : known) {
				if (chunk.isIn(scope) && (kind == GroundChangeKind::Ready || chunk.isPlaced)) {
					out->changes.push_back({name, kind});
				}
			}
		}
		readers.push_back({.changes = out, .scope = scope});
		return out;
	}

	void GroundKeeper::remake(std::span<const Place> outline) {
		std::vector<ChunkName> names;
		for (const ChunkNear& chunk : loading.near(outline, kChunkWaterMeters)) {
			names.push_back(chunk.name);
		}
		loading.remake(names);
	}

	const GroundKeeper::Known* GroundKeeper::find(ChunkName name, GroundScope scope) const {
		const auto found = known.find(name);
		return found != known.end() && found->second.isIn(scope) ? &found->second : nullptr;
	}

	std::shared_ptr<const KeptGround> GroundKeeper::ground(ChunkName name, GroundScope scope) const {
		const Known* chunk = find(name, scope);
		return chunk == nullptr ? nullptr : chunk->ground;
	}

	std::vector<ChunkName> GroundKeeper::names(GroundScope scope) const {
		std::vector<ChunkName> out;
		for (const auto& [name, chunk] : known) {
			if (chunk.isIn(scope)) {
				out.push_back(name);
			}
		}
		return out;
	}

	std::uint64_t GroundKeeper::version(ChunkName name) const {
		const Known* chunk = find(name, GroundScope::All);
		return chunk == nullptr ? 0 : chunk->version;
	}

	bool GroundKeeper::isPlaced(ChunkName name, GroundScope scope) const {
		const Known* chunk = find(name, scope);
		return chunk != nullptr && chunk->isPlaced;
	}

	bool GroundKeeper::markPlaced(ChunkName name, std::uint64_t version) {
		const auto found = known.find(name);
		if (found == known.end() || found->second.version != version) {
			return false;
		}
		if (!std::exchange(found->second.isPlaced, true)) {
			for (const Reader& reader : readers) {
				if (const auto changes = reader.changes.lock(); changes != nullptr && found->second.isIn(reader.scope)) {
					changes->changes.push_back({name, GroundChangeKind::Placed});
				}
			}
		}
		return true;
	}

	std::vector<Place> GroundKeeper::shorePointsNear(const Place& place, double meters, GroundScope scope) const {
		std::vector<Place> out;
		for (const ChunkNear& chunk : loading.near(std::span(&place, 1), meters + kShorePointOffsetMeters)) {
			if (const Known* there = find(chunk.name, scope)) {
				const std::vector<Place> spots = there->ground->answers.shorePointsNear(place, meters);
				out.insert(out.end(), spots.begin(), spots.end());
			}
		}
		return out;
	}

	double GroundKeeper::metersToWater(const Place& place, double searchMeters, GroundScope scope) const {
		double nearest = std::numeric_limits<double>::infinity();
		for (const ChunkNear& chunk : loading.near(std::span(&place, 1), searchMeters)) {
			if (const Known* there = find(chunk.name, scope)) {
				nearest = std::min(nearest, there->ground->answers.metersToWater(place, std::min(searchMeters, nearest)));
			}
		}
		return nearest;
	}

	std::size_t GroundKeeper::bytesHeld() const {
		std::size_t bytes = 0;
		for (const auto& [name, chunk] : known) {
			bytes += chunk.ground->bytes() + chunk.ground->answers.bytes();
		}
		return bytes;
	}

} // namespace world::globe
