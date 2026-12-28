#include "Runner.h"

#include "Checks.h"
#include "InPlaceMesh.h"
#include "Memory.h"
#include "SeparateMesh.h"
#include "WorkBook.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>

namespace prototype {

	const std::vector<VariantEntry>& allVariants() {
		static const std::vector<VariantEntry> all{
			{"detailed", "variant one, detailed ground only: the game today", false, true, true,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<InPlaceMesh>(args, SparseGround::None); }},
			{"sparse", "variant one, with active chunks' ground and water in the same mesh and an edge between the kinds", true, true, true,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<InPlaceMesh>(args, SparseGround::Apart); }},
			{"merged", "the same with one kind of ground: a floor under the edge's cost, with colonists' answers wrong", true, false, true,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<InPlaceMesh>(args, SparseGround::Merged); }},
			{"separate", "variant three: active chunks' ground and water in a mesh of their own, and animals' routes over both by gates", true, true, true,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<SeparateMesh>(args); }, 1.1},
			{"separate-exact", "the same with animals' routes the shortest through any gates", true, true, true,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<SeparateMesh>(args, SeparateOptions{.within = 1.0}); }, 1.0},
			{"separate-first", "the same as separate with colonists' routes before animals'", true, true, true,
			 [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<SeparateMesh>(args, SeparateOptions{.isColonistsFirst = true}); }, 1.1},
		};
		return all;
	}

	const VariantEntry& variantNamed(const std::string& name) {
		const auto found = std::ranges::find_if(allVariants(), [&](const VariantEntry& each) { return name == each.name; });
		if (found == allVariants().end()) {
			throw std::runtime_error("no variant named " + name);
		}
		return *found;
	}

	Steps::Steps(const Play& play, const Budgets& budgets)
		: tick(kTickSeconds / play.scenario.speed),
		  seconds(budgets.isByFrame ? 1.0 / kFramesPerSecond : tick),
		  isByFrame(budgets.isByFrame) {}

	// A tick goes with the frame its time comes in.
	Tick Steps::ticksUntil(Step step) const {
		return isByFrame ? static_cast<Tick>(std::ceil((step + 1) * seconds / tick - 1.0e-6)) : step + 1;
	}

	namespace {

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


		constexpr double kMegabyte = 1.0e6;

		// How long at least one of them ran.
		double secondsCovered(std::vector<std::pair<Clock::time_point, Clock::time_point>> spans) {
			std::ranges::sort(spans);
			double			  all = 0.0;
			Clock::time_point reached = spans.empty() ? Clock::time_point{} : spans.front().first;
			for (const auto& [began, ended] : spans) {
				if (ended > reached) {
					all += secondsBetween(std::max(began, reached), ended);
					reached = ended;
				}
			}
			return all;
		}

		// What was asked and when it came, over a play's steps.
		struct Wait {
			Step askedAt = kNever;
			Step doneAt = kNever;
		};

		// What becomes of a run's asks while it plays.
		struct Books {
			std::vector<Wait>		   grounds;
			std::vector<bool>		   isDropped; // grounds
			std::vector<Wait>		   structures;
			std::vector<Wait>		   routes;
			std::vector<RouteReply>	   answers;
			std::map<std::int32_t, Step> chunksAsked;
			std::vector<double>		   chunkSteps; // from a chunk's arrival to its ground being there
			std::set<std::uint32_t>	   awaiting;   // routes told that ground is on its way
			std::vector<PatchRecord>   patches;
			std::vector<SliceRecord>   slices;
		};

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
			for (const RouteReply& answer : settledAnswers(variantNamed("merged"), map, play)) {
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
		const Steps	 steps(play, options.budgets);
		const double each = steps.secondsEach();
		const auto	 ticks = static_cast<Tick>(play.world.size());

		std::vector<double> dueWaits;	// the simulation's thread, waiting for what is due, by step
		std::vector<double> callWaits;	// blocked in its calls by others
		std::vector<double> calls;		// all the time it spent in them, waits included
		std::vector<double> queryWaits; // the player's side, blocked, by question
		std::vector<double> queryCalls; // and all the time each took
		std::vector<double> oldBytes;	// of older versions, after each step
		std::vector<double> allWaits;	// all of them, by step, for a game with the two on one thread
		// The play's own clock: when each step began, had none been cut short. One that is behind makes the next begin at once.
		std::vector<double> began;
		std::vector<Tick>	stepOfTick; // which step held each tick
		Books				books;
		books.grounds.resize(play.grounds.size());
		books.isDropped.resize(play.grounds.size());
		books.structures.resize(play.structures.size());
		books.routes.resize(play.routes.size());
		books.answers.resize(play.routes.size());
		for (std::vector<double>* one : {&dueWaits, &callWaits, &calls, &queryWaits, &allWaits, &began}) {
			one->reserve(ticks * 4U);
		}

		WaitClock	 waits;
		processorSeconds(); // finds its rate, before anything is timed
		const std::int64_t before = processBytes();
		const auto		   variant = entry.make({.map = map, .play = play, .waits = waits, .budgets = options.budgets});
		const Clock::time_point prepareBegan = Clock::now();
		variant->prepare();
		const double	   prepareSeconds = secondsSince(prepareBegan);
		const std::int64_t prepared = processBytes();
		std::int64_t	   peak = prepared;
		std::vector<std::int64_t> quarters;
		quarters.reserve(8);
		variant->takeLandings();
		variant->takePatches();
		variant->takeSlices();
		const AskQueue::CoverTests testsBefore = variant->coverTests();

		Stage	   stage(play, false);
		const auto noteLandings = [&](Step step) {
			bool hasGround = false;
			for (const Landing& landing : variant->takeLandings()) {
				if (landing.kind == AskKind::Ground) {
					books.grounds[landing.id].doneAt = step;
					books.isDropped[landing.id] = landing.isDropped;
					if (!landing.isDropped) {
						stage.landed(landing.id);
						hasGround = true;
					}
				} else if (landing.kind == AskKind::Structure) {
					books.structures[landing.id].doneAt = step;
				} else if (landing.kind == AskKind::ChunkIn) {
					hasGround = true;
					if (const auto asked = books.chunksAsked.extract(static_cast<std::int32_t>(landing.id))) {
						books.chunkSteps.push_back(static_cast<double>(step - asked.mapped()));
					}
				}
			}
			for (PatchRecord& patch : variant->takePatches()) {
				patch.landedAt = step;
				books.patches.push_back(patch);
			}
			for (SliceRecord& slice : variant->takeSlices()) {
				slice.landedAt = step;
				books.slices.push_back(slice);
			}
			return hasGround;
		};
		// All of a step but the time after it. Gives how long the variant had the thread.
		std::vector<RouteReply> answers;
		const auto				act = [&](Step step, const Requests& requests) {
			 for (const std::int32_t chunk : requests.chunksIn) {
				 books.chunksAsked.insert_or_assign(chunk, step);
			 }
			 for (const std::uint32_t ground : requests.grounds) {
				 books.grounds[ground].askedAt = step;
			 }
			 for (const std::uint32_t structure : requests.structures) {
				 books.structures[structure].askedAt = step;
			 }
			 Clock::time_point begun = Clock::now();
			 variant->beginStep(step, requests);
			 double	   called = secondsSince(begun);
			 const bool hasGround = noteLandings(step);
			 answers.clear();
			 begun = Clock::now();
			 for (const std::uint32_t route : requests.routes) {
				 books.routes[route].askedAt = step;
				 variant->askRoute(play.routes[route]);
			 }
			 if (hasGround) {
				 for (const std::uint32_t route : std::exchange(books.awaiting, {})) {
					 variant->askRoute(play.routes[route]);
				 }
			 }
			 variant->takeAnswers(answers);
			 variant->endStep();
			 called += secondsSince(begun);
			 for (RouteReply& answer : answers) {
				 if (answer.outcome == nav::RouteOutcome::AwaitingMesh) {
					 books.awaiting.insert(answer.id);
				 } else {
					 books.routes[answer.id].doneAt = step;
					 books.answers[answer.id] = std::move(answer);
				 }
			 }
			 return called;
		};

		auto				    query = play.queries.begin();
		const Clock::time_point playBegan = Clock::now();
		Step					step = 0;
		double					clock = 0.0;
		double					busyWork = 0.0;
		for (Tick tick = 0; tick < ticks; ++step) {
			const Clock::time_point stepBegan = Clock::now();
			began.push_back(clock);
			Requests   requests;
			const Tick firstTick = tick;
			for (; tick < std::min(ticks, steps.ticksUntil(step)); ++tick) {
				noteProgress("timed play", tick, ticks);
				if (isQuarter(tick, ticks)) {
					quarters.push_back(processBytes());
				}
				stage.advance(tick, requests);
				stepOfTick.push_back(step);
			}
			if (requests.movers.empty()) {
				// A frame with no tick in it: everyone is where he was.
				Requests still;
				stage.advance(ticks, still);
				requests.movers = std::move(still.movers);
			}
			waits = {};
			calls.push_back(act(step, requests));
			dueWaits.push_back(waits.dueSeconds);
			callWaits.push_back(waits.anotherSeconds);
			double both = waits.dueSeconds + waits.anotherSeconds;
			oldBytes.push_back(static_cast<double>(variant->bytesForOld()));

			const double			other = options.simulationMilliseconds / 1000.0 * (tick - firstTick);
			const Clock::time_point otherBegan = Clock::now();
			while (secondsSince(otherBegan) < other) {
			}
			busyWork += other;

			// Passes until the play's clock shows so much. Where nobody works, that is at once.
			double	   reached = clock;
			const auto waitUntil = [&](double until) {
				while (clock + secondsSince(stepBegan) < until && (options.isPaced || !variant->isIdle())) {
					std::this_thread::yield();
				}
				reached = std::max(clock + secondsSince(stepBegan), until);
			};
			const double ends = (step + 1) * each;
			for (; query != play.queries.end() && query->at * steps.tickSeconds() < ends; ++query) {
				waitUntil(query->at * steps.tickSeconds());
				waits = {};
				const Clock::time_point queryBegan = Clock::now();
				variant->isOpenGround(query->place);
				queryCalls.push_back(secondsSince(queryBegan));
				queryWaits.push_back(waits.anotherSeconds + waits.dueSeconds);
				both += queryWaits.back();
			}
			allWaits.push_back(both);
			waitUntil(ends);
			clock = reached;
			if (step % 20 == 0) {
				peak = std::max(peak, processBytes());
			}
		}
		const double	   playSeconds = secondsSince(playBegan);
		const Step		   last = step;
		const std::int64_t after = processBytes();
		began.push_back(clock);
		const AskQueue::CoverTests tests = variant->coverTests();
		const std::vector<PatchRecord> patches = books.patches;
		const std::vector<SliceRecord> slices = books.slices;
		const std::set<std::uint32_t>  awaitingAtEnd = books.awaiting;

		// Nothing more is asked, and what is still out may come in: late is one thing, and never another.
		const auto isOpen = [](const Wait& wait) { return wait.askedAt != kNever && wait.doneAt == kNever; };
		const Step mostDrain = static_cast<Step>(400.0 * steps.tickSeconds() / each);
		for (Step more = 0; more < mostDrain && (std::ranges::any_of(books.grounds, isOpen) || std::ranges::any_of(books.routes, isOpen)); ++more) {
			Requests requests;
			stage.advance(ticks, requests);
			act(step++, requests);
		}
		const std::int64_t undrainedPeak = std::max(peak, after);
		std::string		   memory = "  memory  " + play.scenario.name + " " + entry.name + ", by quarters of the play:";
		for (const std::int64_t bytes : quarters) {
			memory += " " + megabytes(bytes);
		}
		std::fprintf(stderr, "%s, %s at the end\n", memory.c_str(), megabytes(after).c_str());
		variant->settle();
		const MeshSize size = variant->size();

		// By the play's clock and in ticks of play, up to the play's last step. What hadn't come by then counts at its age.
		const auto until = [&](Step done) { return std::min(done, last); };
		const auto ticksOf = [&](Step from, Step done) { return (until(done) - from) * each / steps.tickSeconds(); };
		const auto millisecondsOf = [&](Step from, Step done) { return (began[until(done)] - began[from]) * 1000.0; };

		std::vector<double> groundTicks; // from asking to being there
		std::int64_t		groundsAsked = 0;
		std::int64_t		groundsDropped = 0;
		std::int64_t		neverIn = 0;
		for (std::size_t id = 0; id < books.grounds.size(); ++id) {
			const Wait& wait = books.grounds[id];
			if (wait.askedAt == kNever) {
				continue;
			}
			++groundsAsked;
			if (books.isDropped[id]) {
				++groundsDropped;
				continue;
			}
			neverIn += wait.doneAt == kNever ? 1 : 0;
			groundTicks.push_back(ticksOf(wait.askedAt, wait.doneAt));
		}
		std::vector<double> structureTicks;
		for (const Wait& wait : books.structures) {
			if (wait.askedAt != kNever) {
				structureTicks.push_back(ticksOf(wait.askedAt, wait.doneAt));
			}
		}
		std::vector<double>	  stopTicks;
		std::vector<double>	  stopMs;
		std::set<std::size_t> whoStopped;
		for (const Stage::Stop& stop : stage.stops()) {
			stopTicks.push_back(stop.until - stop.from);
			const Step ended = stop.until < stepOfTick.size() ? stepOfTick[stop.until] : last;
			stopMs.push_back((began[ended] - began[stepOfTick[stop.from]]) * 1000.0);
			whoStopped.insert(stop.walker);
		}

		struct Routes {
			std::vector<double> ticks;
			std::vector<double> milliseconds;
			std::int64_t		routed = 0;
			std::int64_t		noWay = 0;
			std::int64_t		unanswered = 0; // at the play's end
			std::int64_t		awaiting = 0;	// of those, told that ground is on its way
			std::int64_t		never = 0;		// and none after it either
			std::int64_t		restarts = 0;
			std::int64_t		expansions = 0;
		};
		Routes				byWho[2];
		std::vector<double> ratios;		// of an animal's route to the best
		std::int64_t		missed = 0; // animals told there is no way where there is one
		for (const RouteRequest& route : play.routes) {
			const Wait& wait = books.routes[route.id];
			if (wait.askedAt == kNever) {
				continue; // of someone who had stopped too often to get there
			}
			Routes& of = byWho[static_cast<std::size_t>(route.who)];
			of.ticks.push_back(ticksOf(wait.askedAt, wait.doneAt));
			of.milliseconds.push_back(millisecondsOf(wait.askedAt, wait.doneAt));
			if (wait.doneAt == kNever || wait.doneAt >= last) {
				++of.unanswered;
				of.awaiting += awaitingAtEnd.contains(route.id) ? 1 : 0;
				of.never += wait.doneAt == kNever ? 1 : 0;
				continue;
			}
			const RouteReply& answer = books.answers[route.id];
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

		std::vector<double> stepMs;	  // each patch of ground and nothing else, for each step of a walk in it
		std::vector<double> patchMs;
		std::vector<double> blockedMs;
		std::vector<std::pair<Clock::time_point, Clock::time_point>> worked;
		double				patchProcessor = 0.0;
		double				searchProcessor = 0.0;
		double				searchElapsed = 0.0;
		double				meshSeconds = 0.0;
		double				widthsSeconds = 0.0;
		double				copySeconds = 0.0;
		std::int64_t		copiedBytes = 0;
		std::int64_t		linesCut = 0;
		std::int64_t		changed = 0;
		std::int64_t		misses = 0;
		std::int64_t		searchWork = 0;
		for (const PatchRecord& patch : patches) {
			const double milliseconds = patch.time.elapsedSeconds() * 1000.0;
			patchMs.push_back(milliseconds);
			blockedMs.push_back(patch.blockedSeconds * 1000.0);
			if (patch.grounds > 0 && patch.structures + patch.removals + patch.chunksIn + patch.chunksOut == 0) {
				stepMs.push_back(milliseconds / patch.grounds);
			}
			worked.emplace_back(patch.time.began, patch.time.ended);
			patchProcessor += patch.time.processorSeconds;
			misses += patch.isLate ? 1 : 0;
			meshSeconds += patch.meshSeconds;
			widthsSeconds += patch.widthsSeconds;
			copySeconds += patch.copySeconds;
			copiedBytes += patch.copiedBytes;
			linesCut += patch.linesCut;
			changed += patch.trianglesChanged;
		}
		std::int64_t lateSearches = 0;
		for (const SliceRecord& slice : slices) {
			worked.emplace_back(slice.time.began, slice.time.ended);
			searchProcessor += slice.time.processorSeconds;
			searchElapsed += slice.time.elapsedSeconds();
			searchWork += slice.work;
			lateSearches += slice.isLate ? 1 : 0;
		}

		const auto inMilliseconds = [](std::vector<double> values) {
			for (double& value : values) {
				value *= 1000.0;
			}
			return values;
		};
		const std::vector<double> dueWaitMs = inMilliseconds(dueWaits);
		const std::vector<double> callWaitMs = inMilliseconds(callWaits);
		const std::vector<double> callMs = inMilliseconds(calls);
		const std::vector<double> queryWaitMs = inMilliseconds(queryWaits);
		const std::vector<double> allWaitMs = inMilliseconds(allWaits);
		std::vector<double>		  behindMs;
		for (Step at = 0; at <= last; ++at) {
			behindMs.push_back(std::max(0.0, began[at] - at * each) * 1000.0);
		}

		const WorkSums work = sumWork(options.budgets, patches, slices);
		for (const std::string& fault : work.faults) {
			std::fprintf(stderr, "FAIL  %s %s: %s\n", play.scenario.name.c_str(), entry.name, fault.c_str());
		}

		Row		   row;
		const auto put = [&row](const std::string& name, const std::string& value) { row.emplace_back(name, value); };
		put("case", play.scenario.name);
		put("variant", entry.name);
		put("seed", std::to_string(play.seed));
		put("ticks", std::to_string(ticks));
		put("budgets", options.budgets.isByFrame ? "frame" : "tick");
		put("budget_grounds", std::to_string(options.budgets.grounds));
		put("budget_solids", std::to_string(options.budgets.solids));
		put("budget_removals", std::to_string(options.budgets.removals));
		put("budget_chunks", std::to_string(options.budgets.chunks));
		put("budget_search", std::to_string(options.budgets.search));
		put("budget_span", std::to_string(options.budgets.span));
		put("budget_search_turn", std::to_string(options.budgets.searchTurn));
		put("budget_most_held", std::to_string(options.budgets.mostHeldSteps));
		put("paced", options.isPaced ? "yes" : "no");
		put("wait_max_ms", text(most(allWaitMs)));
		put("wait_p999_ms", text(shareBelow(allWaitMs, 0.999)));
		put("due_wait_max_ms", text(most(dueWaitMs)));
		put("due_wait_total_ms", text(sum(dueWaitMs)));
		put("call_wait_max_ms", text(most(callWaitMs)));
		put("call_wait_p999_ms", text(shareBelow(callWaitMs, 0.999)));
		put("call_wait_total_ms", text(sum(callWaitMs)));
		put("queries", std::to_string(queryWaits.size()));
		put("query_wait_max_ms", text(most(queryWaitMs)));
		put("query_wait_p999_ms", text(shareBelow(queryWaitMs, 0.999)));
		put("query_max_ms", text(most(queryCalls) * 1000.0));
		put("query_total_ms", text(sum(queryCalls) * 1000.0));
		put("patches", std::to_string(patches.size()));
		put("misses", std::to_string(misses));
		put("searches", std::to_string(slices.size()));
		put("search_misses", std::to_string(lateSearches));
		put("rule_faults", std::to_string(work.faultCount));
		put("begun_most_grounds", std::to_string(work.mostBegun.grounds));
		put("begun_most_solids", std::to_string(work.mostBegun.solids));
		put("begun_most_removals", std::to_string(work.mostBegun.removals));
		put("begun_most_chunks", std::to_string(work.mostBegun.chunks));
		put("under_way_most_share", text(work.mostUnderWay));
		put("search_under_way_most_share", text(work.mostSearchUnderWay));
		put("given_longer", std::to_string(work.givenLonger));
		put("caller_work_ms", text(sum(callMs) - sum(dueWaitMs) - sum(callWaitMs)));
		put("caller_max_ms", text(most(callMs)));
		put("cover_tests", std::to_string(tests.count - testsBefore.count));
		put("cover_tests_ms", text((tests.seconds - testsBefore.seconds) * 1000.0));
		put("worker_processor_ms", text((patchProcessor + searchProcessor) * 1000.0));
		put("worker_elapsed_ms", text((sum(patchMs) + searchElapsed * 1000.0)));
		put("worker_busy_share", text(secondsCovered(worked) / clock));
		put("other_work_ms", text(busyWork * 1000.0));
		put("play_ms", text(clock * 1000.0));
		put("slowdown", text(clock / (last * each)));
		put("behind_max_ms", text(most(behindMs)));
		put("behind_end_ms", text(behindMs.back()));
		put("grounds_asked", std::to_string(groundsAsked));
		put("grounds_dropped", std::to_string(groundsDropped));
		put("grounds_never_in", std::to_string(neverIn));
		put("ground_max_ticks", text(most(groundTicks)));
		put("ground_p99_ticks", text(shareBelow(groundTicks, 0.99)));
		put("ground_mean_ticks", text(mean(groundTicks)));
		put("stops", std::to_string(stopTicks.size()));
		put("colonists_stopped", std::to_string(whoStopped.size()));
		put("stop_total_ticks", text(sum(stopTicks)));
		put("stop_max_ticks", text(most(stopTicks)));
		put("stop_max_ms", text(most(stopMs)));
		put("structures", std::to_string(play.structures.size()));
		put("structure_max_ticks", text(most(structureTicks)));
		put("chunks_in", std::to_string(books.chunkSteps.size()));
		put("chunk_max_ticks", text(most(books.chunkSteps) * each / steps.tickSeconds()));
		put("chunk_mean_ticks", text(mean(books.chunkSteps) * each / steps.tickSeconds()));
		put("hopeless_asks", std::to_string(play.hopelessAsks));
		for (const auto& [who, name] : {std::pair{Traveller::Colonist, std::string("colonist")}, std::pair{Traveller::Animal, std::string("animal")}}) {
			const Routes& of = byWho[static_cast<std::size_t>(who)];
			put(name + "_routes", std::to_string(of.ticks.size()));
			put(name + "_routed", std::to_string(of.routed));
			put(name + "_no_way", std::to_string(of.noWay));
			put(name + "_unanswered", std::to_string(of.unanswered));
			put(name + "_awaiting", std::to_string(of.awaiting));
			put(name + "_never", std::to_string(of.never));
			put(name + "_route_max_ticks", text(most(of.ticks)));
			put(name + "_route_p99_ticks", text(shareBelow(of.ticks, 0.99)));
			put(name + "_route_mean_ticks", text(mean(of.ticks)));
			put(name + "_route_max_ms", text(most(of.milliseconds)));
			put(name + "_route_p99_ms", text(shareBelow(of.milliseconds, 0.99)));
			put(name + "_route_mean_ms", text(mean(of.milliseconds)));
			put(name + "_restarts", std::to_string(of.restarts));
			put(name + "_expansions", std::to_string(of.expansions));
		}
		put("animal_length_max_ratio", ratios.empty() ? "" : text(most(ratios)));
		put("animal_length_mean_ratio", ratios.empty() ? "" : text(mean(ratios)));
		put("animal_ways_missed", std::to_string(missed));
		put("patch_max_ms", text(most(patchMs)));
		put("patch_p999_ms", text(shareBelow(patchMs, 0.999)));
		put("patch_total_ms", text(sum(patchMs)));
		put("patch_processor_ms", text(patchProcessor * 1000.0));
		put("patch_blocked_max_ms", text(most(blockedMs)));
		put("step_patches", std::to_string(stepMs.size()));
		put("step_mean_ms", text(mean(stepMs)));
		put("step_p99_ms", text(shareBelow(stepMs, 0.99)));
		put("step_max_ms", text(most(stepMs)));
		put("search_work", std::to_string(searchWork));
		put("search_processor_ms", text(searchProcessor * 1000.0));
		put("mesh_total_ms", text(meshSeconds * 1000.0));
		put("widths_total_ms", text(widthsSeconds * 1000.0));
		put("copy_total_ms", text(copySeconds * 1000.0));
		put("copied_bytes", std::to_string(copiedBytes));
		put("lines_cut", std::to_string(linesCut));
		put("triangles_changed", std::to_string(changed));
		put("triangles", std::to_string(size.triangles));
		put("vertices", std::to_string(size.vertices));
		put("outlines", std::to_string(size.outlines));
		put("mesh_mb", text(static_cast<double>(size.bytes) / kMegabyte));
		put("old_versions_mb", text(mean(oldBytes) / kMegabyte));
		put("old_versions_peak_mb", text(most(oldBytes) / kMegabyte));
		put("memory_prepared_mb", text(static_cast<double>(prepared - before) / kMegabyte));
		put("memory_end_mb", text(static_cast<double>(after - before) / kMegabyte));
		put("memory_peak_mb", text(static_cast<double>(undrainedPeak - before) / kMegabyte));
		put("prepare_seconds", text(prepareSeconds));
		put("play_seconds", text(playSeconds));
		put("note", options.note);

		if (options.hasDetails) {
			std::string name = play.scenario.name;
			std::ranges::replace(name, '/', '-');
			name += std::string("-") + entry.name + (options.budgets.isByFrame ? "-frame" : "") + "-p" + std::to_string(options.budgets.span) + "-t" +
					std::to_string(options.budgets.searchTurn) + "-s" + std::to_string(play.seed);
			std::ofstream byStep(folder / (name + "-steps.csv"));
			byStep << "step,due_wait_ms,call_wait_ms,call_ms,wait_ms,behind_ms\n";
			for (std::size_t at = 0; at < last; ++at) {
				byStep << at << ',' << text(dueWaitMs[at]) << ',' << text(callWaitMs[at]) << ',' << text(callMs[at]) << ',' << text(allWaitMs[at])
					   << ',' << text(behindMs[at]) << '\n';
			}
			std::ofstream byRoute(folder / (name + "-routes.csv"));
			byRoute << "route,who,asked,answered,outcome,meters,best_meters,restarts,expansions\n"; // -1 for none
			const auto stepOrNone = [](Step at) { return at == kNever ? std::int64_t{-1} : static_cast<std::int64_t>(at); };
			for (const RouteRequest& route : play.routes) {
				const Wait&		  wait = books.routes[route.id];
				const RouteReply& answer = books.answers[route.id];
				const auto		  shortest = best.find(route.id);
				byRoute << route.id << ',' << (route.who == Traveller::Colonist ? "colonist" : "animal") << ',' << stepOrNone(wait.askedAt) << ','
						<< stepOrNone(wait.doneAt) << ',' << (wait.doneAt != kNever ? static_cast<int>(answer.outcome) : -1) << ','
						<< text(answer.lengthMeters) << ',' << text(shortest == best.end() ? -1.0 : shortest->second) << ',' << answer.restarts << ','
						<< answer.expansions << '\n';
			}
			std::ofstream byPatch(folder / (name + "-patches.csv"));
			byPatch << "started,due,late,area,grounds,solids,removals,structures,chunks_in,chunks_out,elapsed_ms,processor_ms,mesh_ms,widths_ms,"
					   "copy_ms,blocked_ms,copied_bytes,lines_cut,triangles_changed\n";
			for (const PatchRecord& patch : patches) {
				byPatch << patch.startedAt << ',' << patch.dueAt << ',' << patch.isLate << ',' << patch.area << ',' << patch.grounds << ','
						<< patch.solids << ',' << patch.removals << ',' << patch.structures << ',' << patch.chunksIn << ',' << patch.chunksOut << ','
						<< text(patch.time.elapsedSeconds() * 1000.0) << ',' << text(patch.time.processorSeconds * 1000.0) << ','
						<< text(patch.meshSeconds * 1000.0) << ',' << text(patch.widthsSeconds * 1000.0) << ',' << text(patch.copySeconds * 1000.0)
						<< ',' << text(patch.blockedSeconds * 1000.0) << ',' << patch.copiedBytes << ',' << patch.linesCut << ','
						<< patch.trianglesChanged << '\n';
			}
			std::ofstream bySlice(folder / (name + "-searches.csv"));
			bySlice << "started,due,late,work,elapsed_ms,processor_ms";
			for (const char* kind : kWorkKindNames) {
				bySlice << ',' << kind;
			}
			bySlice << ",legs,straight_legs,legs_without_room,whole_seams\n";
			for (const SliceRecord& slice : slices) {
				bySlice << slice.startedAt << ',' << slice.dueAt << ',' << slice.isLate << ',' << slice.work << ','
						<< text(slice.time.elapsedSeconds() * 1000.0) << ',' << text(slice.time.processorSeconds * 1000.0);
				for (const std::int64_t parts : slice.tally.parts) {
					bySlice << ',' << text(static_cast<double>(parts) / kPartsOfWork);
				}
				bySlice << ',' << slice.tally.legs << ',' << slice.tally.straightLegs << ',' << slice.tally.legsWithoutRoom << ','
						<< slice.tally.wholeSeams << '\n';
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
			{"wait_max_ms", "wait max"},	  {"wait_p999_ms", "99.9%"},		 {"due_wait_max_ms", "due"},
			{"call_wait_max_ms", "call"},	  {"query_wait_max_ms", "query"},	 {"misses", "misses"},
			{"stops", "stops"},				  {"stop_max_ticks", "longest"},	 {"grounds_never_in", "not in"},
			{"colonist_route_mean_ticks", "col tk"}, {"colonist_route_max_ticks", "max"}, {"colonist_unanswered", "open"},
			{"animal_route_mean_ticks", "ani tk"},	 {"animal_route_max_ticks", "max"},	  {"animal_unanswered", "open"},
			{"animal_length_mean_ratio", "length"},	 {"step_mean_ms", "step ms"},		  {"caller_work_ms", "caller"},
			{"worker_processor_ms", "workers"},		 {"slowdown", "slower"},			  {"mesh_mb", "mesh MB"},
			{"memory_peak_mb", "peak MB"},
		};
		std::printf("%-32s %-9s %-9s", "case (waits in ms)", "variant", "by");
		for (const auto& [name, title] : shown) {
			std::printf(" %8s", title);
		}
		std::printf("\n");
		std::string note;
		bool		hasFaults = false;
		while (std::getline(in, line)) {
			const std::vector<std::string> cells = cellsOf(line);
			const auto					   cell = [&](const std::string& name) {
				  const auto at = static_cast<std::size_t>(std::ranges::find(names, name) - names.begin());
				  return at < cells.size() ? cells[at] : std::string();
			};
			// Its span and its search's turn.
			const std::string by = cell("budgets") + " " + cell("budget_span") + "/" + cell("budget_search_turn");
			std::printf("%-32s %-9s %-9s", (cell("case") + " s" + cell("seed")).c_str(), cell("variant").c_str(), by.c_str());
			for (const auto& [name, title] : shown) {
				const std::string value = cell(name);
				if (value.empty()) {
					std::printf(" %8s", "-");
				} else {
					std::printf(" %8.*f", value.find('.') == std::string::npos ? 0 : (std::string(name) == "animal_length_mean_ratio" ? 3 : 2), std::atof(value.c_str()));
				}
			}
			const bool isFaulty = cell("rule_faults") != "0";
			std::printf(isFaulty ? "  FAIL, outside the budgets\n" : "\n");
			hasFaults = hasFaults || isFaulty;
			note = cell("note");
		}
		if (hasFaults) {
			std::printf("rows with FAIL broke a rule that is the same for all variants, and don't count\n");
		}
		std::printf("%s\n", note.c_str());
	}

} // namespace prototype
