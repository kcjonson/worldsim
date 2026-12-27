#include "Stage.h"

#include <algorithm>

namespace prototype {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::Place;

	Stage::Stage(const Play& play, bool isNobodyStopped)
		: play(play),
		  planet(play.planet),
		  isNobodyStopped(isNobodyStopped),
		  walkers(play.walkers.size()) {
		for (const std::int32_t chunk : play.chunksBefore) {
			++held[chunk];
			++heldByColonists[chunk];
		}
		for (const std::uint32_t ground : play.groundsBefore) {
			landed(ground);
		}
	}

	void Stage::landed(std::uint32_t ground) {
		const GroundAsk& ask = play.grounds[ground];
		if (ask.mover < 0) {
			return;
		}
		Walker& walker = walkers[static_cast<std::size_t>(ask.mover)];
		if (ask.number > walker.servedNumber) {
			walker.servedNumber = ask.number;
			walker.servedCentre = ask.centre;
		}
	}

	bool Stage::mayGoOn(const Walker& walker, const WalkerScript& script) const {
		if (isNobodyStopped) {
			return true;
		}
		if (!walker.servedCentre) {
			return false;
		}
		const double to = groundDistanceMeters(planet, *walker.servedCentre, script.places[walker.next]);
		return to <= kGroundMeters - kSightMeters ||
			   (walker.next > 0 && to <= groundDistanceMeters(planet, *walker.servedCentre, script.places[walker.next - 1]));
	}

	// Never in and out in one step.
	void Stage::take(std::int32_t chunk, std::map<std::int32_t, int>& holders, std::vector<std::int32_t>& in, std::vector<std::int32_t>& out) {
		if (++holders[chunk] == 1 && std::erase(out, chunk) == 0) {
			in.push_back(chunk);
		}
	}
	void Stage::leave(std::int32_t chunk, std::map<std::int32_t, int>& holders, std::vector<std::int32_t>& in, std::vector<std::int32_t>& out) {
		if (--holders.at(chunk) == 0) {
			holders.erase(chunk);
			if (std::erase(in, chunk) == 0) {
				out.push_back(chunk);
			}
		}
	}

	void Stage::advance(Tick tick, Requests& requests) {
		if (tick < play.world.size()) {
			const WorldTick& world = play.world[tick];
			for (const std::int32_t chunk : world.chunksLeft) {
				leave(chunk, held, requests.chunksIn, requests.chunksOut);
			}
			for (const std::int32_t chunk : world.chunksTaken) {
				take(chunk, held, requests.chunksIn, requests.chunksOut);
			}
			requests.structures.insert(requests.structures.end(), world.structures.begin(), world.structures.end());
			requests.routes.insert(requests.routes.end(), world.routes.begin(), world.routes.end());
		}
		requests.movers.clear();
		for (std::size_t at = 0; at < walkers.size(); ++at) {
			Walker&				walker = walkers[at];
			const WalkerScript& script = play.walkers[at];
			if (tick < play.world.size() && walker.next < script.places.size()) {
				if (mayGoOn(walker, script)) {
					walker.stop.reset();
					for (; walker.nextEvent < script.events.size() && script.events[walker.nextEvent].at == walker.next; ++walker.nextEvent) {
						const WalkerEvent& event = script.events[walker.nextEvent];
						const auto		   chunk = static_cast<std::int32_t>(event.id);
						if (event.what == WalkerEvent::What::Ground) {
							requests.grounds.push_back(event.id);
						} else if (event.what == WalkerEvent::What::Route) {
							requests.routes.push_back(event.id);
						} else if (event.what == WalkerEvent::What::ChunkTaken) {
							take(chunk, held, requests.chunksIn, requests.chunksOut);
							take(chunk, heldByColonists, requests.chunksReached, requests.chunksForsaken);
						} else {
							leave(chunk, held, requests.chunksIn, requests.chunksOut);
							leave(chunk, heldByColonists, requests.chunksReached, requests.chunksForsaken);
						}
					}
					++walker.next;
				} else {
					if (!walker.stop) {
						walker.stop = stopped.size();
						stopped.push_back({at, tick, tick});
					}
					stopped[*walker.stop].until = tick + 1;
				}
			}
			requests.movers.push_back(script.places[walker.next == 0 ? 0 : walker.next - 1]);
		}
	}

	void Stage::letGoOfChunks(Requests& requests) {
		for (const auto& [chunk, holders] : std::exchange(held, {})) {
			requests.chunksOut.push_back(chunk);
		}
		heldByColonists.clear();
	}

} // namespace prototype
