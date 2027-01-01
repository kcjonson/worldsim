// world-sim-replay: plays one game twice, headless and by a fixed step, and says where the two first differ. With a
// recording it is that game (world-sim --record-orders makes one), and without one a Quick Start with work made up for it.

#include "HeadlessGame.h"
#include "MadeUpWork.h"

#include "scenes/game/dev/SimulationJson.h"

#include <ecs/SimulationChecksum.h>
#include <ecs/World.h>
#include <ecs/systems/TimeSystem.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim;

	constexpr double kDefaultSeconds = 60.0;

	struct Asked {
		std::string	   recording;
		double		   seconds = 0.0; // 0: the recording and a little more, or kDefaultSeconds
		double		   stepsASecond = 60.0;
		MadeUpWork	   work{.colonists = 3};
		Workers		   workers = Workers::LandWhenDone;
		ecs::GameSpeed speed = ecs::GameSpeed::Normal;
		bool		   help = false;
	};

	std::optional<Asked> read(std::span<char*> arguments) {
		Asked asked;
		for (std::size_t index = 1; index < arguments.size(); ++index) {
			const std::string word = arguments[index];
			const auto		  number = index + 1 < arguments.size() ? readNumber(arguments[index + 1]) : std::nullopt;
			if (word == "--wait-for-workers") {
				asked.workers = Workers::WaitedFor;
			} else if (word == "--ten-times") {
				asked.speed = ecs::GameSpeed::VeryFast;
			} else if (word == "--help") {
				asked.help = true;
			} else if (word == "--seconds" || word == "--steps-a-second" || word == "--colonists" || word == "--deer" || word == "--rooms") {
				if (!number || *number < 0.0) {
					std::fprintf(stderr, "%s takes a number\n", word.c_str());
					return std::nullopt;
				}
				++index;
				if (word == "--seconds") {
					asked.seconds = *number;
				} else if (word == "--steps-a-second") {
					asked.stepsASecond = std::max(*number, 1.0);
				} else if (word == "--colonists") {
					asked.work.colonists = static_cast<std::size_t>(*number);
				} else if (word == "--rooms") {
					asked.work.rooms = static_cast<std::size_t>(*number);
				} else {
					asked.work.deer = static_cast<std::size_t>(*number);
				}
			} else if (word.starts_with("--") || !asked.recording.empty()) {
				std::fprintf(stderr, "%s isn't understood\n", word.c_str());
				return std::nullopt;
			} else {
				asked.recording = word;
			}
		}
		return asked;
	}

	void tell(const std::vector<ecs::SimulationChecksum>& one, const std::vector<ecs::SimulationChecksum>& other, double stepsASecond) {
		std::set<ecs::ChecksumPart> known;
		for (std::size_t step = 0; step < one.size(); ++step) {
			for (const ecs::ChecksumPart part : one[step].partsUnlike(other[step])) {
				if (known.insert(part).second) {
					std::printf(
						"%-12s first differs at step %zu, %.2f s\n",
						ecs::checksumPartName(part),
						step + 1,
						static_cast<double>(step + 1) / stepsASecond
					);
				}
			}
		}
		if (known.empty()) {
			std::printf("the same in all %zu steps\n", one.size());
		}
	}

} // namespace

int main(int argc, char* argv[]) {
	const std::optional<Asked> asked = read(std::span(argv, static_cast<std::size_t>(argc)));
	if (!asked || asked->help) {
		std::printf("world-sim-replay [recording] [--seconds n] [--steps-a-second n] [--wait-for-workers]\n"
					"                 [--colonists n] [--deer n] [--rooms n] [--ten-times]   the made-up game's, without a recording\n"
					"The planet is planets/quickstart.wsplanet, or the one WORLDSIM_PLANET names.\n"
					"Exit code: 0 the two were the same, 1 they weren't, 2 there was nothing to play.\n");
		return asked ? 0 : 2;
	}
	const std::shared_ptr<const worldgen::GeneratedWorld> planet = readPlanet();
	if (planet == nullptr) {
		std::fprintf(stderr, "no planet to play on\n");
		return 2;
	}
	const std::optional<world::WorldGrid> grid = world::WorldGrid::planet(planet->derived.planetRadiusMeters);
	if (!grid) {
		std::fprintf(stderr, "no world can be laid on a planet of that size\n");
		return 2;
	}
	const world::WorldGrid::Scope installed(*grid);
	const GameData				  data;
	for (const std::string& error : data.errors()) {
		std::fprintf(stderr, "%s\n", error.c_str());
	}
	if (!data.errors().empty()) {
		return 2;
	}

	RecordedGame game;
	if (asked->recording.empty()) {
		const std::optional<RecordedStart> start = quickStartOn(planet);
		if (!start) {
			std::fprintf(stderr, "the planet has nowhere to land\n");
			return 2;
		}
		game.start = *start;
	} else {
		std::ifstream file(asked->recording);
		RecordingRead read = readRecording(file);
		if (!read.game) {
			std::fprintf(stderr, "%s: %s\n", asked->recording.c_str(), read.problem.c_str());
			return 2;
		}
		game = std::move(*read.game);
		if (game.start.worldSeed != planet->params.seed) {
			std::fprintf(stderr, "it was played on another planet, seed %llu\n", static_cast<unsigned long long>(game.start.worldSeed));
			return 2;
		}
	}
	const double recorded = game.orders.empty() ? 0.0 : game.orders.back().seconds;
	const double seconds = asked->seconds > 0.0 ? asked->seconds : std::max(kDefaultSeconds, recorded + 10.0);
	const auto	 steps = static_cast<std::size_t>(seconds * asked->stepsASecond);

	const HeadlessGame::Args args{
		.data = data,
		.planet = planet,
		.game = game,
		.stepSeconds = static_cast<float>(1.0 / asked->stepsASecond),
		.workers = asked->workers,
	};
	std::string problem;
	const auto	prepare = [&](HeadlessGame& begun) {
		 if (asked->recording.empty()) {
			 problem = giveWork(begun, asked->work);
			 begun.entities().getSystem<ecs::TimeSystem>().setSpeed(asked->speed);
		 }
	};
	const Playthrough first = playThrough(args, steps, prepare);
	if (!problem.empty()) {
		std::fprintf(stderr, "%s\n", problem.c_str());
		return 2;
	}
	const Playthrough second = playThrough(args, steps, prepare);
	for (const std::string& refusal : first.refusals) {
		std::printf("not given: %s\n", refusal.c_str());
	}
	tell(first.sums, second.sums, asked->stepsASecond);
	if (!first.sums.empty()) {
		std::printf("the first ended at %s\n", checksumJson(first.sums.back()).c_str()); // to set beside another run of this program
	}
	return first.sums == second.sums ? 0 : 1;
}
