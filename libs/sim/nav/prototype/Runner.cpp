#include "Runner.h"

#include "Checks.h"
#include "InPlaceMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
// After windows.h, which it needs.
#include <psapi.h>
#endif

namespace prototype {

	const std::vector<VariantEntry>& allVariants() {
		static const std::vector<VariantEntry> all{
			{"detailed", "variant one, detailed ground only: the game today", false, 0.0,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<InPlaceMesh>(args, SparseGround::None); }},
			{"sparse", "variant one, with active chunks' ground and water in the same mesh, fenced off from colonists", true, 2.0 * kFenceOverlapMeters,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<InPlaceMesh>(args, SparseGround::Fenced); }},
			{"merged", "the same without the fence: a floor under its cost, with colonists' answers wrong", true, 0.0,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<InPlaceMesh>(args, SparseGround::Merged); }},
		};
		return all;
	}

	namespace {

		// Of the whole process, so each run has one of its own.
		double megabytes() {
#ifdef _WIN32
			PROCESS_MEMORY_COUNTERS_EX counters{};
			GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters);
			return static_cast<double>(counters.PrivateUsage) / 1.0e6;
#else
			return 0.0;
#endif
		}

		// The value that a share of them don't pass.
		double shareBelow(std::vector<double> values, double share) {
			if (values.empty()) {
				return 0.0;
			}
			std::ranges::sort(values);
			const auto at = static_cast<std::size_t>(std::ceil(share * static_cast<double>(values.size())));
			return values[std::min(values.size() - 1, at == 0 ? 0 : at - 1)];
		}
		double most(const std::vector<double>& values) {
			return values.empty() ? 0.0 : *std::ranges::max_element(values);
		}
		double sum(const std::vector<double>& values) {
			double all = 0.0;
			for (const double value : values) {
				all += value;
			}
			return all;
		}
		double mean(const std::vector<double>& values) {
			return values.empty() ? 0.0 : sum(values) / static_cast<double>(values.size());
		}

		std::string text(double value) {
			char out[40];
			std::snprintf(out, sizeof out, "%.4f", value);
			return out;
		}

		std::filesystem::path bestRoutesFile(const Play& play, const std::filesystem::path& folder) {
			std::string name = play.scenario.name;
			std::ranges::replace(name, '/', '-');
			return folder / "reference" / (name + "-s" + std::to_string(play.seed) + ".csv");
		}

		// Nothing when there is no file of this play.
		std::optional<std::map<std::uint32_t, double>> readBestRoutes(
			const CountryMap& map, const Play& play, const std::filesystem::path& folder
		) {
			std::ifstream in(bestRoutesFile(play, folder));
			std::string	  line;
			if (!std::getline(in, line) || line != std::to_string(fingerprintOf(map, play))) {
				return std::nullopt;
			}
			std::map<std::uint32_t, double> best;
			while (std::getline(in, line)) {
				std::uint32_t id = 0;
				double		  meters = 0.0;
				if (std::sscanf(line.c_str(), "%u,%lf", &id, &meters) == 2) {
					best.emplace(id, meters);
				}
			}
			return best;
		}

	} // namespace

	void prepareBestRoutes(const CountryMap& map, const Play& play, const std::filesystem::path& folder) {
		if (readBestRoutes(map, play, folder)) {
			return;
		}
		const std::filesystem::path file = bestRoutesFile(play, folder);
		const std::filesystem::path unfinished = file.string() + ".part";
		std::filesystem::create_directories(file.parent_path());
		{
			std::ofstream lines(unfinished);
			lines << fingerprintOf(map, play) << '\n';
			const auto merged = std::ranges::find_if(allVariants(), [](const VariantEntry& each) { return std::string("merged") == each.name; });
			for (const RouteReply& answer : settledAnswers(*merged, map, play)) {
				if (play.routes[answer.id].who == Traveller::Animal && answer.outcome == nav::RouteOutcome::Routed) {
					lines << answer.id << ',' << text(answer.lengthMeters) << '\n';
				}
			}
		}
		std::filesystem::rename(unfinished, file);
	}

	Row play(const VariantEntry& entry, const CountryMap& map, const Play& play, const RunOptions& options, const std::filesystem::path& folder) {
		std::map<std::uint32_t, double> best;
		if (entry.hasSparseGround && play.scenario.animals > 0) {
			auto found = readBestRoutes(map, play, folder);
			if (!found) {
				throw std::runtime_error("no best routes of this play at " + bestRoutesFile(play, folder).string());
			}
			best = std::move(*found);
		}
		const double				period = kTickSeconds / play.scenario.speed;
		const std::size_t			ticks = play.ticks.size();
		constexpr Tick				kAskAgainEvery = 10; // for ground that is on its way
		std::vector<double>			tickWaits;			 // the simulation's thread, blocked, by tick
		std::vector<double>			tickCalls;			 // all the time it spent in the variant
		std::vector<double>			queryWaits;			 // the player's side, blocked
		std::vector<double>			allWaits;			 // both, by tick, for a game with the two on one thread
		// When each tick began had none been cut short, in seconds: one that runs over puts off all after it.
		std::vector<double>			clock{0.0};
		std::vector<double>			overruns;			 // how long after its time each tick ended
		std::vector<Tick>			askedAt(play.routes.size());
		std::vector<Tick>			answeredAt(play.routes.size(), kNever);
		std::vector<RouteReply>		answerOf(play.routes.size());
		std::vector<Tick>			landedAt(play.grounds.size(), kNever);
		std::vector<Tick>			structureAt(play.structures.size(), kNever);
		std::vector<PatchRecord>	patches;
		std::map<std::int32_t, Tick> arrivalAsked;
		std::vector<double>			chunkTicks; // from a chunk's arrival to its ground being there
		std::multimap<Tick, std::uint32_t> askAgain;
		std::vector<RouteReply>		answers;
		for (std::vector<double>* each : {&tickWaits, &tickCalls, &queryWaits, &overruns}) {
			each->reserve(ticks);
		}
		patches.reserve(ticks + 1);

		WaitClock	 waits;
		const double before = megabytes();
		const auto	 variant = entry.make({.map = map, .play = play, .waits = waits});
		const Clock::time_point prepareBegan = Clock::now();
		variant->prepare();
		const double prepareSeconds = secondsSince(prepareBegan);
		const double prepared = megabytes();
		double		 peak = prepared;
		variant->takeLandings();
		variant->takePatches();
		for (const std::uint32_t ground : play.groundsBefore) {
			landedAt[ground] = 0;
		}

		const auto noteLandings = [&](Tick tick) {
			for (const Landing& landing : variant->takeLandings()) {
				if (landing.kind == AskKind::Ground) {
					landedAt[landing.id] = tick;
				} else if (landing.kind == AskKind::Structure) {
					structureAt[landing.id] = tick;
				} else if (landing.kind == AskKind::ChunkIn) {
					if (const auto asked = arrivalAsked.extract(static_cast<std::int32_t>(landing.id))) {
						chunkTicks.push_back(static_cast<double>(tick - asked.mapped()));
					}
				}
			}
			for (const PatchRecord& patch : variant->takePatches()) {
				patches.push_back(patch);
			}
		};

		const Clock::time_point begun = Clock::now();
		for (Tick tick = 0; tick < ticks; ++tick) {
			const TickRequests& requests = play.ticks[tick];
			for (const std::int32_t chunk : requests.chunksIn) {
				arrivalAsked.insert_or_assign(chunk, tick);
			}
			const Clock::time_point tickBegan = Clock::now();
			waits.seconds = 0.0;
			variant->beginTick(tick, requests);
			for (const std::uint32_t route : requests.routes) {
				askedAt[route] = tick;
				variant->askRoute(play.routes[route]);
			}
			for (auto again = askAgain.begin(); again != askAgain.end() && again->first <= tick; again = askAgain.erase(again)) {
				variant->askRoute(play.routes[again->second]);
			}
			double called = secondsSince(tickBegan);
			while (secondsSince(tickBegan) < called + options.simulationMilliseconds / 1000.0) {
			}
			const Clock::time_point ending = Clock::now();
			answers.clear();
			variant->takeAnswers(answers);
			variant->endTick();
			called += secondsSince(ending);
			tickWaits.push_back(waits.seconds);
			tickCalls.push_back(called);
			overruns.push_back(std::max(0.0, secondsSince(tickBegan) - period));
			noteLandings(tick);
			for (const RouteReply& answer : answers) {
				if (answer.outcome == nav::RouteOutcome::AwaitingMesh) {
					askAgain.emplace(tick + kAskAgainEvery, answer.id);
				} else {
					answeredAt[answer.id] = tick;
					answerOf[answer.id] = answer;
				}
			}

			const auto waitUntil = [&](double seconds) {
				while (secondsSince(tickBegan) < seconds && (options.isPaced || !variant->isIdle())) {
					std::this_thread::yield();
				}
			};
			double both = tickWaits.back();
			for (const TickRequests::Query& query : requests.queries) {
				waitUntil(query.at * period);
				waits.seconds = 0.0;
				variant->isOpenGround(query.place);
				queryWaits.push_back(waits.seconds);
				both += waits.seconds;
			}
			allWaits.push_back(both);
			waitUntil(period);
			clock.push_back(clock.back() + std::max(period, secondsSince(tickBegan)));
			if (tick % 20 == 0) {
				peak = std::max(peak, megabytes());
			}
		}
		const double playSeconds = secondsSince(begun);
		const double after = megabytes();
		const MeshSize size = variant->size();

		// What the play asked for and never got in its time.
		std::vector<double> late;		// ticks after a colonist had to stand for it
		std::vector<double> lateMs;
		std::vector<double> groundTicks; // from asking to being there
		std::int64_t		neverLanded = 0;
		std::int64_t		neededGrounds = 0;
		for (const TickRequests& requests : play.ticks) {
			for (const std::uint32_t id : requests.grounds) {
				const GroundAsk& ask = play.grounds[id];
				const Tick		 landed = landedAt[id];
				neverLanded += landed == kNever && ask.neededBy != kNever ? 1 : 0;
				if (landed != kNever) {
					groundTicks.push_back(static_cast<double>(landed - ask.askedAt));
				}
				if (ask.neededBy != kNever) {
					++neededGrounds;
					const Tick until = landed == kNever ? static_cast<Tick>(ticks) : landed;
					late.push_back(std::max(0.0, static_cast<double>(until) - static_cast<double>(ask.neededBy)));
					lateMs.push_back(std::max(0.0, clock[until] - clock[ask.neededBy]) * 1000.0);
				}
			}
		}
		std::vector<double> structureTicks;
		for (const StructureAsk& ask : play.structures) {
			structureTicks.push_back(static_cast<double>(std::min<Tick>(structureAt[ask.id], static_cast<Tick>(ticks)) - ask.askedAt));
		}
		struct Routes {
			std::vector<double> ticks;
			std::vector<double> milliseconds;
			std::int64_t		routed = 0;
			std::int64_t		noWay = 0;
			std::int64_t		unanswered = 0;
			std::int64_t		awaiting = 0; // of those, told that ground is on its way
			std::int64_t		restarts = 0;
			std::int64_t		expansions = 0;
			double				oldestUnanswered = 0.0;
		};
		Routes				byWho[2];
		std::vector<double> ratios; // of an animal's route to the best
		std::int64_t		missed = 0; // animals told there is no way where there is one
		for (const RouteRequest& route : play.routes) {
			Routes& of = byWho[static_cast<std::size_t>(route.who)];
			if (answeredAt[route.id] == kNever) {
				++of.unanswered;
				of.awaiting += std::ranges::any_of(askAgain, [&](const auto& again) { return again.second == route.id; }) ? 1 : 0;
				of.oldestUnanswered = std::max(of.oldestUnanswered, static_cast<double>(ticks - route.askedAt));
				continue;
			}
			const RouteReply& answer = answerOf[route.id];
			of.ticks.push_back(static_cast<double>(answeredAt[route.id] - route.askedAt));
			of.milliseconds.push_back((clock[answeredAt[route.id]] - clock[route.askedAt]) * 1000.0);
			(answer.outcome == nav::RouteOutcome::Routed ? of.routed : of.noWay) += 1;
			of.restarts += answer.restarts;
			of.expansions += answer.expansions;
			if (const auto shortest = best.find(route.id); shortest != best.end()) {
				if (answer.outcome == nav::RouteOutcome::Routed) {
					ratios.push_back(answer.lengthMeters / shortest->second);
				} else {
					++missed;
				}
			}
		}

		std::vector<double> stepSeconds; // each patch that has a step of a walk in it, for each step in it
		std::vector<double> patchSeconds;
		std::vector<double> blocked;
		double				meshSeconds = 0.0;
		double				widthsSeconds = 0.0;
		double				sparseSeconds = 0.0;
		double				copySeconds = 0.0;
		std::int64_t		copiedBytes = 0;
		std::int64_t		linesCut = 0;
		std::int64_t		changed = 0;
		for (const PatchRecord& patch : patches) {
			patchSeconds.push_back(patch.workSeconds() * 1000.0);
			blocked.push_back(patch.blockedSeconds * 1000.0);
			if (patch.grounds > 0) {
				stepSeconds.push_back(patch.workSeconds() * 1000.0 / patch.grounds);
			}
			meshSeconds += patch.meshSeconds;
			widthsSeconds += patch.widthsSeconds;
			sparseSeconds += patch.sparseSeconds;
			copySeconds += patch.copySeconds;
			copiedBytes += patch.copiedBytes;
			linesCut += patch.linesCut;
			changed += patch.trianglesChanged;
		}
		const auto inMilliseconds = [](std::vector<double> values) {
			for (double& value : values) {
				value *= 1000.0;
			}
			return values;
		};
		const std::vector<double> tickWaitMs = inMilliseconds(tickWaits);
		const std::vector<double> tickCallMs = inMilliseconds(tickCalls);
		const std::vector<double> queryWaitMs = inMilliseconds(queryWaits);
		const std::vector<double> allWaitMs = inMilliseconds(allWaits);
		const std::vector<double> overrunMs = inMilliseconds(overruns);

		Row		   row;
		const auto put = [&row](const char* name, const std::string& value) { row.emplace_back(name, value); };
		put("case", play.scenario.name);
		put("variant", entry.name);
		put("seed", std::to_string(play.seed));
		put("ticks", std::to_string(ticks));
		put("wait_max_ms", text(most(allWaitMs)));
		put("wait_p999_ms", text(shareBelow(allWaitMs, 0.999)));
		put("tick_wait_max_ms", text(most(tickWaitMs)));
		put("tick_wait_p999_ms", text(shareBelow(tickWaitMs, 0.999)));
		put("tick_wait_mean_ms", text(mean(tickWaitMs)));
		put("tick_call_max_ms", text(most(tickCallMs)));
		put("tick_call_p999_ms", text(shareBelow(tickCallMs, 0.999)));
		put("tick_call_mean_ms", text(mean(tickCallMs)));
		put("queries", std::to_string(queryWaits.size()));
		put("query_wait_max_ms", text(most(queryWaitMs)));
		put("query_wait_p999_ms", text(shareBelow(queryWaitMs, 0.999)));
		put("ticks_over_time", std::to_string(std::ranges::count_if(overruns, [](double each) { return each > 0.0; })));
		put("slowdown", text(clock.back() / (static_cast<double>(ticks) * period)));
		put("overrun_max_ms", text(most(overrunMs)));
		put("grounds_asked", std::to_string(play.grounds.size() - play.groundsBefore.size()));
		put("grounds_needed", std::to_string(neededGrounds));
		put("grounds_late", std::to_string(std::ranges::count_if(late, [](double each) { return each > 0.0; })));
		put("ground_late_max_ticks", text(most(late)));
		put("ground_late_max_ms", text(most(lateMs)));
		put("ground_late_mean_ticks", text(mean(late)));
		put("grounds_never_in", std::to_string(neverLanded));
		put("ground_max_ticks", text(most(groundTicks)));
		put("ground_p99_ticks", text(shareBelow(groundTicks, 0.99)));
		put("ground_mean_ticks", text(mean(groundTicks)));
		put("structures", std::to_string(play.structures.size()));
		put("structure_max_ticks", text(most(structureTicks)));
		put("chunks_in", std::to_string(chunkTicks.size()));
		put("chunk_max_ticks", text(most(chunkTicks)));
		put("chunk_mean_ticks", text(mean(chunkTicks)));
		for (const auto& [who, name] : {std::pair{Traveller::Colonist, std::string("colonist")}, std::pair{Traveller::Animal, std::string("animal")}}) {
			const Routes& of = byWho[static_cast<std::size_t>(who)];
			put((name + "_routes").c_str(), std::to_string(of.ticks.size() + static_cast<std::size_t>(of.unanswered)));
			put((name + "_routed").c_str(), std::to_string(of.routed));
			put((name + "_no_way").c_str(), std::to_string(of.noWay));
			put((name + "_unanswered").c_str(), std::to_string(of.unanswered));
			put((name + "_awaiting").c_str(), std::to_string(of.awaiting));
			put((name + "_unanswered_oldest_ticks").c_str(), text(of.oldestUnanswered));
			put((name + "_route_max_ticks").c_str(), text(most(of.ticks)));
			put((name + "_route_p99_ticks").c_str(), text(shareBelow(of.ticks, 0.99)));
			put((name + "_route_mean_ticks").c_str(), text(mean(of.ticks)));
			put((name + "_route_max_ms").c_str(), text(most(of.milliseconds)));
			put((name + "_route_p99_ms").c_str(), text(shareBelow(of.milliseconds, 0.99)));
			put((name + "_route_mean_ms").c_str(), text(mean(of.milliseconds)));
			put((name + "_restarts").c_str(), std::to_string(of.restarts));
			put((name + "_expansions").c_str(), std::to_string(of.expansions));
		}
		put("animal_length_max_ratio", ratios.empty() ? "" : text(most(ratios)));
		put("animal_length_mean_ratio", ratios.empty() ? "" : text(mean(ratios)));
		put("animal_ways_missed", std::to_string(missed));
		put("patches", std::to_string(patches.size()));
		put("patch_max_ms", text(most(patchSeconds)));
		put("patch_p999_ms", text(shareBelow(patchSeconds, 0.999)));
		put("step_mean_ms", text(mean(stepSeconds)));
		put("step_p99_ms", text(shareBelow(stepSeconds, 0.99)));
		put("step_max_ms", text(most(stepSeconds)));
		put("patch_blocked_max_ms", text(most(blocked)));
		put("patch_total_ms", text(sum(patchSeconds)));
		put("mesh_total_ms", text(meshSeconds * 1000.0));
		put("widths_total_ms", text(widthsSeconds * 1000.0));
		put("sparse_total_ms", text(sparseSeconds * 1000.0));
		put("copy_total_ms", text(copySeconds * 1000.0));
		put("copied_bytes", std::to_string(copiedBytes));
		put("lines_cut", std::to_string(linesCut));
		put("triangles_changed", std::to_string(changed));
		put("triangles", std::to_string(size.triangles));
		put("vertices", std::to_string(size.vertices));
		put("outlines", std::to_string(size.outlines));
		put("memory_prepared_mb", text(prepared - before));
		put("memory_end_mb", text(after - before));
		put("memory_peak_mb", text(std::max(peak, after) - before));
		put("prepare_seconds", text(prepareSeconds));
		put("play_seconds", text(playSeconds));
		put("note", options.note);

		if (options.hasDetails) {
			std::string name = play.scenario.name;
			std::ranges::replace(name, '/', '-');
			name += std::string("-") + entry.name + "-s" + std::to_string(play.seed);
			std::ofstream byTick(folder / (name + "-ticks.csv"));
			byTick << "tick,tick_wait_ms,call_ms,wait_ms,overrun_ms\n";
			for (std::size_t tick = 0; tick < ticks; ++tick) {
				byTick << tick << ',' << text(tickWaitMs[tick]) << ',' << text(tickCallMs[tick]) << ',' << text(allWaitMs[tick]) << ','
					   << text(overrunMs[tick]) << '\n';
			}
			std::ofstream byRoute(folder / (name + "-routes.csv"));
			byRoute << "route,who,asked,answered,outcome,meters,best_meters,restarts,expansions\n"; // -1 for none
			for (const RouteRequest& route : play.routes) {
				const bool		  isAnswered = answeredAt[route.id] != kNever;
				const RouteReply& answer = answerOf[route.id];
				const auto		  shortest = best.find(route.id);
				byRoute << route.id << ',' << (route.who == Traveller::Colonist ? "colonist" : "animal") << ',' << route.askedAt << ','
						<< (isAnswered ? static_cast<std::int64_t>(answeredAt[route.id]) : -1) << ','
						<< (isAnswered ? static_cast<int>(answer.outcome) : -1) << ',' << text(answer.lengthMeters) << ','
						<< text(shortest == best.end() ? -1.0 : shortest->second) << ',' << answer.restarts << ',' << answer.expansions << '\n';
			}
			std::ofstream byPatch(folder / (name + "-patches.csv"));
			byPatch << "tick,grounds,obstacles,structures,chunks_in,chunks_out,mesh_ms,widths_ms,sparse_ms,copy_ms,blocked_ms,copied_bytes,lines_cut,"
					   "triangles_changed\n";
			for (const PatchRecord& patch : patches) {
				byPatch << patch.startedAt << ',' << patch.grounds << ',' << patch.obstacles << ',' << patch.structures << ',' << patch.chunksIn << ','
						<< patch.chunksOut << ',' << text(patch.meshSeconds * 1000.0) << ',' << text(patch.widthsSeconds * 1000.0) << ','
						<< text(patch.sparseSeconds * 1000.0) << ',' << text(patch.copySeconds * 1000.0) << ','
						<< text(patch.blockedSeconds * 1000.0) << ',' << patch.copiedBytes << ',' << patch.linesCut << ',' << patch.trianglesChanged
						<< '\n';
			}
		}
		return row;
	}

	void appendRow(const Row& row, const std::filesystem::path& file) {
		const auto line = [&](const auto& cell) {
			std::string out;
			for (std::size_t at = 0; at < row.size(); ++at) {
				out += (at == 0 ? "\"" : ",\"") + cell(row[at]) + '"';
			}
			return out;
		};
		const std::string names = line([](const auto& each) { return each.first; });
		std::string		  namesThere;
		std::getline(std::ifstream(file), namesThere);
		if (!namesThere.empty() && namesThere != names) {
			throw std::runtime_error(file.string() + " has other columns: give another --name");
		}
		std::ofstream out(file, std::ios::app);
		if (namesThere.empty()) {
			out << names << '\n';
		}
		out << line([](const auto& each) { return each.second; }) << '\n';
		if (!out.flush()) {
			throw std::runtime_error("could not write " + file.string());
		}
	}

	void printTable(const std::filesystem::path& file) {
		std::ifstream in(file);
		std::string	  line;
		const auto	  cellsOf = [](const std::string& whole) {
			   std::vector<std::string> cells(1);
			   bool						isQuoted = false;
			   for (const char letter : whole) {
				   if (letter == '"') {
					   isQuoted = !isQuoted;
				   } else if (letter == ',' && !isQuoted) {
					   cells.emplace_back();
				   } else {
					   cells.back() += letter;
				   }
			   }
			   return cells;
		};
		std::getline(in, line);
		const std::vector<std::string> names = cellsOf(line);
		const std::vector<std::pair<const char*, const char*>> shown{
			{"wait_max_ms", "wait max"},			 {"wait_p999_ms", "99.9%"},			   {"tick_wait_max_ms", "tick"},
			{"query_wait_max_ms", "query"},
			{"grounds_late", "late"},				 {"ground_late_max_ticks", "by tk"},   {"colonist_route_mean_ticks", "col tk"},
			{"colonist_route_max_ticks", "max"},	 {"animal_route_mean_ticks", "ani tk"}, {"animal_route_max_ticks", "max"},
			{"animal_unanswered", "open"},			 {"animal_length_mean_ratio", "length"}, {"step_mean_ms", "step ms"},
			{"slowdown", "slower"},					 
			{"copy_total_ms", "copy ms"},			 {"memory_end_mb", "MB"},
		};
		std::printf("%-34s %-9s", "case (waits in ms)", "variant");
		for (const auto& [name, title] : shown) {
			std::printf(" %8s", title);
		}
		std::printf("\n");
		std::string note;
		while (std::getline(in, line)) {
			const std::vector<std::string> cells = cellsOf(line);
			const auto					   cell = [&](const std::string& name) {
				  const auto at = static_cast<std::size_t>(std::ranges::find(names, name) - names.begin());
				  return at < cells.size() ? cells[at] : std::string();
			};
			std::printf("%-34s %-9s", cell("case").c_str(), cell("variant").c_str());
			for (const auto& [name, title] : shown) {
				const std::string value = cell(name);
				if (value.empty()) {
					std::printf(" %8s", "-");
				} else {
					std::printf(" %8.*f", value.find('.') == std::string::npos ? 0 : (std::string(name) == "animal_length_mean_ratio" ? 3 : 2), std::atof(value.c_str()));
				}
			}
			std::printf("\n");
			note = cell("note");
		}
		std::printf("%s\n", note.c_str());
	}

} // namespace prototype
