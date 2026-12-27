// Plays the recorded play on each variant and measures it, or checks that its answers are right.
//
//   mesh-prototype [--list] [--filter text,text] [--cases file] [--smoke] [--part 1/4] [--variants detailed,sparse]
//                  [--seeds 1,2,3] [--check] [--feed-check] [--paced] [--simulation-ms 2] [--details] [--note text]
//                  [--country folder] [--out folder] [--name run]
//
// Each run is a process of its own, so that memory is its own too. Rows go on the end of <out>/<name>.csv.

#include "Checks.h"
#include "Runner.h"

#include <test-support/RepoRoot.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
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
		const std::vector<std::string> flags{"--list", "--smoke", "--check", "--feed-check", "--paced", "--details", "--reference"};
		const std::vector<std::string> named{
			"--filter", "--cases", "--part", "--variants", "--seeds", "--simulation-ms", "--note", "--country", "--out", "--name", "--one"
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

	const VariantEntry& variantNamed(const std::string& name) {
		for (const VariantEntry& entry : allVariants()) {
			if (name == entry.name) {
				return entry;
			}
		}
		throw std::runtime_error("no variant named " + name);
	}

	std::filesystem::path referenceFile(const std::filesystem::path& folder, const Scenario& scenario, const std::string& seed) {
		std::string name = scenario.name;
		std::ranges::replace(name, '/', '-');
		return folder / "reference" / (name + "-s" + seed + ".csv");
	}

	// One case, seed, and variant, in this process.
	int runOne(const Options& options, const std::filesystem::path& countries, const std::filesystem::path& out) {
		const Scenario scenario = chosen(options).at(0);
		const Country  country = loadCountry(countries / (scenario.country + ".country"));
		const auto	   map = std::make_unique<CountryMap>(country);
		const std::string seed = options.get("--seeds");
		const Play		  play = makePlay(*map, scenario, std::stoull(seed));
		if (options.has("--reference")) {
			const std::filesystem::path file = referenceFile(out, scenario, seed);
			const std::filesystem::path unfinished = file.string() + ".part";
			std::filesystem::create_directories(file.parent_path());
			{
				std::ofstream lines(unfinished);
				for (const RouteReply& answer : settledAnswers(variantNamed("merged"), *map, play)) {
					if (play.routes[answer.id].who == Traveller::Animal && answer.outcome == nav::RouteOutcome::Routed) {
						char line[64];
						std::snprintf(line, sizeof line, "%u,%.4f\n", answer.id, answer.lengthMeters);
						lines << line;
					}
				}
			}
			std::filesystem::rename(unfinished, file);
			return 0;
		}
		if (options.has("--feed-check")) {
			const CheckResult result = compareWithNavFeed(*map, play);
			std::printf("  %s  %s: %s\n", result.isPassed ? "ok  " : "FAIL", result.name.c_str(), result.detail.c_str());
			return result.isPassed ? 0 : 1;
		}
		const VariantEntry& entry = variantNamed(options.get("--variants"));
		if (options.has("--check")) {
			bool isPassed = true;
			for (const CheckResult& result : checkVariant(entry, *map, play)) {
				std::printf("  %s  %s: %s\n", result.isPassed ? "ok  " : "FAIL", result.name.c_str(), result.detail.c_str());
				isPassed = isPassed && result.isPassed;
			}
			return isPassed ? 0 : 1;
		}
		RunOptions run;
		run.isPaced = options.has("--paced");
		run.simulationMilliseconds = std::stod(options.get("--simulation-ms", "0"));
		run.hasDetails = options.has("--details");
		run.note = options.get("--note", run.note);
		appendRow(prototype::play(entry, *map, play, run, out), out / (options.get("--name", "run") + ".csv"));
		return 0;
	}

	int run(int count, char** arguments) {
		const Options				options = read(count, arguments);
		const std::filesystem::path home = test_support::repoRoot() / "build" / "mesh-prototype";
		const std::filesystem::path countries = options.get("--country", home.string());
		const std::filesystem::path out = options.get("--out", home.string());
		std::filesystem::create_directories(out);
		if (options.has("--one")) {
			return runOne(options, countries, out);
		}

		const std::vector<Scenario> cases = chosen(options);
		if (options.has("--list")) {
			for (const Scenario& scenario : cases) {
				std::printf("%s\n", scenario.name.c_str());
			}
			return 0;
		}
		std::vector<std::string> variants = partsOf(options.get("--variants", "detailed,sparse"));
		if (options.has("--feed-check")) {
			variants = {"detailed"}; // it isn't about any of them
		}
		const std::vector<std::string> seeds = partsOf(options.get("--seeds", "1"));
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
		for (const char* flag : {"--check", "--feed-check", "--paced", "--details"}) {
			more += options.has(flag) ? std::string(" ") + flag : "";
		}
		for (const char* name : {"--simulation-ms", "--note", "--name"}) {
			more += options.has(name) ? std::string(" ") + name + " " + quoted(options.get(name)) : "";
		}
		const bool isTimed = !options.has("--check") && !options.has("--feed-check");

		int failures = 0;
		for (const Scenario& scenario : cases) {
			for (const std::string& seed : seeds) {
				if (isTimed && scenario.animals > 0 && !std::filesystem::exists(referenceFile(out, scenario, seed))) {
					if (launch(scenario, seed, "merged", " --reference") != 0) {
						throw std::runtime_error("the best routes of " + scenario.name + " could not be worked out");
					}
				}
				for (const std::string& variant : variants) {
					const auto begun = std::chrono::steady_clock::now();
					if (!isTimed) {
						std::printf("%s, %s, seed %s\n", scenario.name.c_str(), variant.c_str(), seed.c_str());
					}
					const int  result = launch(scenario, seed, variant, more);
					const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
					std::printf("%s%s %s seed %s: %.1f s\n", result == 0 ? "" : "FAILED ", scenario.name.c_str(), variant.c_str(), seed.c_str(), seconds);
					failures += result == 0 ? 0 : 1;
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
