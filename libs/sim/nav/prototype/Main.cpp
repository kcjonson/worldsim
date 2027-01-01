// Plays the recorded play on each variant and measures it, or checks that its answers are right.
//
//   mesh-prototype [--list] [--filter text,text] [--cases file] [--smoke] [--part 1/4] [--variants detailed,sparse]
//                  [--seeds 1,2,3] [--ticks 1200] [--check [--settled-only]] [--feed-check] [--interface-check] [--handover-check] [--by-frame] [--grounds 3]
//                  [--solids 96] [--removals 384] [--chunks 3] [--search 54000] [--span 1,4] [--search-turn 1,4] [--paced] [--simulation-ms 2] [--details]
//                  [--note text] [--country folder] [--out folder] [--name run] [--limit-minutes 20]
//                  [--limit-gb 4]
//
// Each run is a process of its own, so that memory is its own too. Rows go on the end of <out>/<name>.csv. Without --seeds a
// case has those of its own (Scenario.cpp). The budgets are for each tick of play, or with --by-frame for each frame, where
// they begin at the game's own. --settled-only leaves out all of --check that is under load, where kept versions take most of the
// memory. --span and --search-turn take a list each, and every case is played with each pair of the two.

#include "Checks.h"
#include "HandoverCases.h"
#include "Memory.h"
#include "Pens.h"
#include "Runner.h"
#include "Walls.h"

#include <test-support/RepoRoot.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

	using namespace prototype;

	std::vector<std::string> partsOf(const std::string& list) {
		std::vector<std::string> parts(1);
		for (const char letter : list) {
			if (letter == ',') {
				parts.emplace_back();
			} else {
				parts.back() += letter;
			}
		}
		std::erase(parts, "");
		return parts;
	}

	struct Options {
		std::map<std::string, std::string> values;

		bool		has(const std::string& name) const { return values.contains(name); }
		std::string get(const std::string& name, const std::string& otherwise = "") const {
			const auto found = values.find(name);
			return found == values.end() ? otherwise : found->second;
		}
	};

	Options read(int count, char** arguments) {
		const std::vector<std::string> flags{"--list", "--smoke", "--check", "--settled-only", "--load-only", "--feed-check", "--interface-check", "--handover-check", "--by-frame", "--paced", "--details", "--reference"};
		const std::vector<std::string> named{
			"--ticks", "--grounds", "--solids", "--removals", "--chunks", "--search", "--span", "--search-turn", "--filter", "--cases", "--part", "--variants", "--seeds", "--simulation-ms", "--note", "--country", "--out", "--name", "--one", "--limit-minutes", "--limit-gb"
		};
		Options options;
		for (int at = 1; at < count; ++at) {
			const std::string name = arguments[at];
			if (std::ranges::find(flags, name) != flags.end()) {
				options.values[name] = "";
			} else if (std::ranges::find(named, name) != named.end() && at + 1 < count) {
				options.values[name] = arguments[++at];
			} else {
				throw std::runtime_error("not known, or without its value: " + name);
			}
		}
		return options;
	}

	std::vector<Scenario> chosen(const Options& options) {
		std::vector<std::string> names;
		if (options.has("--cases")) {
			std::ifstream file(options.get("--cases"));
			if (!file) {
				throw std::runtime_error("no case list at " + options.get("--cases"));
			}
			for (std::string line; std::getline(file, line);) {
				std::erase(line, '\r');
				if (!line.empty() && line.front() != '#') {
					names.push_back(line);
				}
			}
		}
		const std::vector<std::string> filters = partsOf(options.get("--filter"));
		std::vector<Scenario>		   out;
		std::vector<std::string>	   found;
		for (const Scenario& scenario : allScenarios()) {
			if (!options.has("--cases") && !options.has("--one") && scenario.isSmoke != options.has("--smoke") && !options.has("--list")) {
				continue;
			}
			if (options.has("--one") && scenario.name != options.get("--one")) {
				continue;
			}
			if (!names.empty() && std::ranges::find(names, scenario.name) == names.end()) {
				continue;
			}
			if (!filters.empty() && std::ranges::none_of(filters, [&](const std::string& each) { return scenario.name.find(each) != std::string::npos; })) {
				continue;
			}
			out.push_back(scenario);
			found.push_back(scenario.name);
		}
		for (const std::string& name : names) {
			if (filters.empty() && std::ranges::find(found, name) == found.end()) {
				throw std::runtime_error("no case named " + name);
			}
		}
		if (options.has("--part")) {
			int part = 0;
			int parts = 0;
			if (std::sscanf(options.get("--part").c_str(), "%d/%d", &part, &parts) != 2 || part < 1 || part > parts) {
				throw std::runtime_error("--part takes one like 2/4");
			}
			std::vector<Scenario> mine;
			for (std::size_t at = static_cast<std::size_t>(part - 1); at < out.size(); at += static_cast<std::size_t>(parts)) {
				mine.push_back(out[at]);
			}
			out = std::move(mine);
		}
		return out;
	}

	Budgets budgetsOf(const Options& options) {
		Budgets	   budgets = options.has("--by-frame") ? Budgets::ofGame() : Budgets::ofPlay();
		const auto read = [&](const char* name, auto& budget) {
			if (options.has(name)) {
				budget = static_cast<std::remove_reference_t<decltype(budget)>>(std::stoll(options.get(name)));
				if (budget < 1) {
					throw std::runtime_error(std::string(name) + " has to be more than nothing");
				}
			}
		};
		read("--grounds", budgets.grounds);
		read("--solids", budgets.solids);
		read("--removals", budgets.removals);
		read("--chunks", budgets.chunks);
		read("--search", budgets.search);
		read("--span", budgets.span);
		read("--search-turn", budgets.searchTurn);
		if (budgets.isByFrame && (budgets.span != 1 || budgets.searchTurn != 1)) {
			throw std::runtime_error("a frame's work is done by the next one: --span and --search-turn are for ticks");
		}
		return budgets;
	}

	bool print(const std::vector<CheckResult>& results) {
		bool isPassed = true;
		for (const CheckResult& result : results) {
			std::printf("  %s  %s: %s\n", result.isPassed ? "ok  " : "FAIL", result.name.c_str(), result.detail.c_str());
			isPassed = isPassed && result.isPassed;
		}
		std::fflush(stdout); // what is known so far outlives a run that is ended
		return isPassed;
	}

	// A search on a mesh that changed under it can go round for ever, and would hold up every run after it.
	void failAfter(double minutes) {
		std::thread([minutes] {
			std::this_thread::sleep_for(std::chrono::duration<double, std::ratio<60>>(minutes));
			std::fprintf(stderr, "FAIL  not done after %g minutes\n", minutes);
			std::_Exit(4);
		}).detach();
	}

	void limitMemoryOf(const Options& options, const std::string& run) {
		const double gigabytes = std::stod(options.get("--limit-gb", "4"));
		if (!(gigabytes > 0.0)) {
			throw std::runtime_error("--limit-gb has to be more than nothing");
		}
		limitMemory(gigabytes, run);
	}

	// One case, seed, and variant, in this process.
	int runOne(const Options& options, const std::filesystem::path& countries, const std::filesystem::path& out) {
		failAfter(std::stod(options.get("--limit-minutes", "20")));
		limitMemoryOf(options, options.get("--one") + " " + options.get("--variants") + " seed " + options.get("--seeds"));
		Scenario	   scenario = chosen(options).at(0);
		scenario.ticks = static_cast<std::uint32_t>(std::stoul(options.get("--ticks", std::to_string(scenario.ticks))));
		Country		   country = loadCountry(countries / (scenario.country + ".country"));
		addPens(country);
		if (scenario.kind == Kind::Walls) {
			addWalls(country);
		}
		const auto	   map = std::make_unique<CountryMap>(country);
		const std::string seed = options.get("--seeds");
		const Play		  play = makePlay(*map, scenario, std::stoull(seed));
		if (options.has("--reference")) {
			prepareBestRoutes(*map, play, out);
			return 0;
		}
		if (options.has("--feed-check")) {
			return print({compareWithNavFeed(*map, play)}) ? 0 : 1;
		}
		if (options.has("--interface-check")) {
			return print(checkInterface(*map, play)) ? 0 : 1;
		}
		const VariantEntry& entry = variantNamed(options.get("--variants"));
		if (options.has("--check")) {
			if (options.has("--load-only")) {
				std::printf("  SKIPPED  the settled part, by --load-only\n");
			}
			const bool isSettled = options.has("--load-only") || print(checkSettled(entry, *map, play));
			if (options.has("--settled-only")) {
				std::printf("  SKIPPED  the part under load, by --settled-only: nothing is known of answers and landings while work is under way\n");
				return isSettled ? 0 : 1;
			}
			Budgets	   budgets = budgetsOf(options);
			const bool isRight = print(checkUnsettled(entry, *map, play, budgets));
			if (!scenario.isSmoke) {
				return isRight && isSettled ? 0 : 1;
			}
			budgets.search = std::max<std::int64_t>(2, budgets.search / scenario.slowSearchPart);
			return print(checkUnsettled(entry, *map, play, budgets)) && isRight && isSettled ? 0 : 1;
		}
		RunOptions run;
		run.budgets = budgetsOf(options);
		run.isPaced = options.has("--paced");
		run.simulationMilliseconds = std::stod(options.get("--simulation-ms", "0"));
		run.hasDetails = options.has("--details");
		run.note = options.get("--note", run.note);
		const Row row = prototype::play(entry, *map, play, run, out);
		appendRow(row, out / (options.get("--name", "run") + ".csv"));
		return std::ranges::find(row, "rule_faults", &Row::value_type::first)->second == "0" ? 0 : 1;
	}

	int run(int count, char** arguments) {
		const Options				options = read(count, arguments);
		if ((options.has("--settled-only") || options.has("--load-only")) && !options.has("--check")) {
			throw std::runtime_error("--settled-only and --load-only are parts of --check");
		}
		if (options.has("--settled-only") && options.has("--load-only")) {
			throw std::runtime_error("--settled-only and --load-only leave nothing to check");
		}
		if (options.has("--handover-check")) {
			limitMemoryOf(options, "--handover-check");
			return print(checkHandover()) ? 0 : 1;
		}
		const std::filesystem::path home = test_support::repoRoot() / "build" / "mesh-prototype";
		const std::filesystem::path countries = options.get("--country", home.string());
		const std::filesystem::path out = options.get("--out", home.string());
		std::filesystem::create_directories(out);
		if (options.has("--one")) {
			return runOne(options, countries, out);
		}

		std::vector<std::string> spans; // the options for each pair
		{
			const auto listOf = [&](const char* name) {
				const std::vector<std::string> list = partsOf(options.get(name));
				return list.empty() ? std::vector<std::string>{""} : list;
			};
			for (const std::string& span : listOf("--span")) {
				for (const std::string& turn : listOf("--search-turn")) {
					Options one = options;
					std::string& command = spans.emplace_back();
					for (const auto& [name, value] : {std::pair{"--span", span}, std::pair{"--search-turn", turn}}) {
						if (!value.empty()) {
							one.values[name] = value;
							command += std::string(" ") + name + " " + value;
						}
					}
					budgetsOf(one); // to say what is wrong with them once
				}
			}
		}
		std::vector<Scenario> cases = chosen(options);
		if (options.has("--interface-check") && !options.has("--filter") && !options.has("--cases")) {
			// It needs enough at once to show anything, and walls: the least of those with them, and the one with trees to fell.
			std::erase_if(cases, [](const Scenario& each) { return !each.isSmoke || (each.kind != Kind::Build && each.kind != Kind::Walls); });
		}
		if (options.has("--list")) {
			for (const Scenario& scenario : cases) {
				std::printf("%s\n", scenario.name.c_str());
			}
			return 0;
		}
		std::vector<std::string> variants = partsOf(options.get("--variants", "detailed,sparse"));
		if (options.has("--feed-check") || options.has("--interface-check")) {
			variants = {"detailed"}; // they aren't about any of them
			spans = {""};
		}
		const auto					   quoted = [](const std::string& each) { return "\"" + each + "\""; };
		const auto					   launch = [&](const Scenario& scenario, const std::string& seed, const std::string& variant, const std::string& more) {
			std::string command = quoted(std::filesystem::absolute(arguments[0]).string()) + " --one " + scenario.name + " --seeds " + seed +
								  " --variants " + variant + " --country " + quoted(countries.string()) + " --out " + quoted(out.string()) + more;
#ifdef _WIN32
			command = quoted(command); // cmd takes the outer pair off
#endif
			std::fflush(stdout);
			return std::system(command.c_str());
		};
		std::string more;
		for (const char* flag : {"--check", "--settled-only", "--load-only", "--feed-check", "--interface-check", "--by-frame", "--paced", "--details"}) {
			more += options.has(flag) ? std::string(" ") + flag : "";
		}
		for (const char* name : {"--ticks", "--grounds", "--solids", "--removals", "--chunks", "--search", "--simulation-ms", "--note", "--name", "--limit-minutes", "--limit-gb"}) {
			more += options.has(name) ? std::string(" ") + name + " " + quoted(options.get(name)) : "";
		}
		const bool isTimed = !options.has("--check") && !options.has("--feed-check") && !options.has("--interface-check");

		int failures = 0;
		for (const Scenario& scenario : cases) {
			std::vector<std::string> seeds = partsOf(options.get("--seeds"));
			if (seeds.empty()) {
				std::ranges::transform(scenario.seeds, std::back_inserter(seeds), [](std::uint64_t each) { return std::to_string(each); });
			}
			const std::string forReference = " --reference" + (options.has("--ticks") ? " --ticks " + options.get("--ticks") : "") +
											 (options.has("--limit-gb") ? " --limit-gb " + options.get("--limit-gb") : "");
			for (const std::string& seed : seeds) {
				if (isTimed && scenario.animals > 0 && launch(scenario, seed, "merged", forReference) != 0) {
					throw std::runtime_error("the best routes of " + scenario.name + " could not be worked out");
				}
				for (const std::string& variant : variants) {
					for (const std::string& span : spans) {
						const auto begun = std::chrono::steady_clock::now();
						if (!isTimed) {
							std::printf("%s, %s, seed %s%s\n", scenario.name.c_str(), variant.c_str(), seed.c_str(), span.c_str());
						}
						const int	 result = launch(scenario, seed, variant, more + span);
						const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
						std::printf(
							"%s%s %s seed %s%s: %.1f s\n", result == 0 ? "" : "FAILED ", scenario.name.c_str(), variant.c_str(), seed.c_str(),
							span.c_str(), seconds
						);
						failures += result == 0 ? 0 : 1;
					}
				}
			}
		}
		if (isTimed && std::filesystem::exists(out / (options.get("--name", "run") + ".csv"))) {
			std::printf("\n");
			printTable(out / (options.get("--name", "run") + ".csv"));
		}
		return failures == 0 ? 0 : 1;
	}

} // namespace

int main(int count, char** arguments) {
	try {
		return run(count, arguments);
	} catch (const std::exception& error) {
		std::fprintf(stderr, "%s\n", error.what());
		return 1;
	}
}
