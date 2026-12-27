#include "VersionChecks.h"

#include "KindMesh.h"
#include "Runner.h"
#include "Stage.h"
#include "VersionCounts.h"
#include "VersionReads.h"
#include "VersionRoutes.h"
#include "WorkBook.h"

#include <globe/Frame.h>
#include <globe/Place.h>
#include <nav/NavInputBuilder.h>
#include <nav/globe/NavOutlines.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace prototype {

	using geometry::globe::Frame;
	using geometry::globe::KindMesh;
	using geometry::globe::KindWorkspace;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::globe::Planet;

	namespace {

		CheckResult resultOf(const std::string& name, const std::vector<std::string>& faults, std::string detail) {
			for (const std::string& fault : faults) {
				detail += "; " + fault;
			}
			return {.name = name, .isPassed = faults.empty(), .detail = std::move(detail)};
		}

		CheckResult checkPlay(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets) {
			std::vector<std::string> faults;
			const auto				 wrong = [&faults](const std::string& what) {
				  if (faults.size() < 5) {
					  faults.push_back(what);
				  }
			};
			WaitClock  waits;
			const auto variant = entry.make({.map = map, .play = play, .waits = waits, .budgets = budgets, .keeps = Kept::Few});
			variant->prepare();
			variant->takeLandings();

			Stage					stage(play, false);
			const Steps				steps(play, budgets);
			const auto				ticks = static_cast<Tick>(play.world.size());
			std::set<std::uint32_t> open;
			std::set<std::uint32_t> awaiting;
			std::uint64_t			validated = 0;
			std::int64_t			versions = 0;
			std::int64_t			noWayBehind = 0;
			std::int64_t			mostForOld = 0;
			Tick					tick = 0;
			Step					step = 0;
			constexpr Step			kDrain = 4000;
			Step					drained = 0;
			for (; tick < ticks || (drained < kDrain && !open.empty()); ++step) {
				Requests requests;
				for (; tick < std::min(ticks, steps.ticksUntil(step)); ++tick) {
					stage.advance(tick, requests);
				}
				if (requests.movers.empty()) {
					stage.advance(ticks, requests);
					drained += tick == ticks ? 1 : 0;
				}
				variant->beginStep(step, requests);
				const std::uint64_t newest = variant->version();
				if (newest != validated) {
					validated = newest;
					++versions;
					if (const std::string fault = variant->validate(); !fault.empty()) {
						wrong("the version landed at step " + std::to_string(step) + ": " + fault);
					}
				}
				bool hasGround = false;
				for (const Landing& landing : variant->takeLandings()) {
					hasGround = hasGround || landing.kind != AskKind::Structure;
					if (landing.kind == AskKind::Ground && !landing.isDropped) {
						stage.landed(landing.id);
					}
				}
				for (const std::uint32_t route : requests.routes) {
					open.insert(route);
					variant->askRoute(play.routes[route]);
				}
				if (hasGround) {
					for (const std::uint32_t route : std::exchange(awaiting, {})) {
						variant->askRoute(play.routes[route]);
					}
				}
				std::vector<RouteReply> answers;
				variant->takeAnswers(answers);
				for (const RouteReply& answer : answers) {
					if (answer.outcome == nav::RouteOutcome::AwaitingMesh) {
						awaiting.insert(answer.id);
						continue;
					}
					open.erase(answer.id);
					if (answer.outcome == nav::RouteOutcome::NoKnownWay && answer.version != newest &&
						variant->searchAgain(newest, play.routes[answer.id], SearchWay::AsAsked)) {
						++noWayBehind;
						if (answer.restarts == 0) {
							wrong(
								"route " + std::to_string(answer.id) + " at step " + std::to_string(step) +
								": no way, never asked again, and there is one on the newest version"
							);
						}
					}
				}
				variant->endStep();
				mostForOld = std::max(mostForOld, variant->bytesForOld());
			}

			variant->settle();
			std::vector<RouteReply> last;
			variant->takeAnswers(last);
			variant->beginStep(step, {}); // which lets go of what those named
			variant->endStep();
			variant->settle();
			VersionCounts counts;
			variant->takeVersionCounts(counts);
			if (const std::int64_t left = variant->bytesForOld(); left != 0) {
				wrong(std::to_string(left) + " bytes are counted for older versions, and there are none");
			}
			if (mostForOld <= 0) {
				wrong("nothing was ever counted for older versions");
			}
			const SearchCounts& searches = counts.searches;
			// Its walls move while they are searched round, and each that goes may open a way.
			if (play.scenario.kind == Kind::Walls && searches.wayClosed > 0 && searches.mayBeLonger == 0) {
				wrong("walls went while ways were searched for, and no search was told");
			}
			return resultOf(
				"versions, " + std::to_string(budgets.search) +
					" of search a step: each is sound, and \"no way\" is asked again where one opened",
				faults,
				std::to_string(versions) + " versions, " + std::to_string(counts.gaveWay) + " patches gave way; no way asked again " +
					std::to_string(searches.noWayAskedAgain) + ", then found " + std::to_string(searches.noWayThenFound) +
					", behind the newest " + std::to_string(noWayBehind) + "; ways closed " + std::to_string(searches.wayClosed) +
					", at the cap " + std::to_string(searches.closedAtCap) + ", maybe longer " + std::to_string(searches.mayBeLonger) +
					", most restarts " + std::to_string(searches.mostRestarts) + "; at most " + std::to_string(mostForOld) +
					" bytes for older versions"
			);
		}

		// What a variant told of a play of these checks' own, asked step by step and then settled.
		struct Told {
			std::vector<std::pair<Step, Landing>> landings;
			std::vector<PatchRecord>			  patches;
			VersionCounts						  counts;
			bool								  isAsMadeFresh = false;

			std::vector<Step> landedAt(AskKind kind, std::uint32_t id) const {
				std::vector<Step> steps;
				for (const auto& [step, landing] : landings) {
					if (landing.kind == kind && landing.id == id) {
						steps.push_back(step);
					}
				}
				return steps;
			}
		};
		Told tellOf(
			const VariantEntry&					 entry,
			const CountryMap&					 map,
			const Play&							 play,
			const Budgets&						 budgets,
			Step								 steps,
			const std::function<Requests(Step)>& askedAt
		) {
			Told	   told;
			WaitClock  waits;
			const auto variant = entry.make({.map = map, .play = play, .waits = waits, .budgets = budgets});
			variant->prepare();
			variant->takeLandings();
			variant->takePatches();
			for (Step step = 0; step < steps; ++step) {
				variant->beginStep(step, askedAt(step));
				for (const Landing& landing : variant->takeLandings()) {
					told.landings.emplace_back(step, landing);
				}
				variant->endStep();
				for (PatchRecord& patch : variant->takePatches()) {
					patch.landedAt = step;
					told.patches.push_back(patch);
				}
			}
			variant->takeVersionCounts(told.counts);
			variant->settle();
			told.isAsMadeFresh = variant->facts() == variant->factsMadeFresh();
			return told;
		}

		// Chunks that aren't there before a play, the nearest to the middle first. Fewer than `count` where the country has no more.
		std::vector<std::int32_t> chunksNotIn(const CountryMap& map, const Play& play, std::size_t count) {
			std::vector<std::int32_t> chunks;
			for (std::int32_t chunk = 0; chunk < static_cast<std::int32_t>(map.country().chunks.size()) && chunks.size() < count; ++chunk) {
				if (std::ranges::find(play.chunksBefore, chunk) == play.chunksBefore.end()) {
					chunks.push_back(chunk);
				}
			}
			return chunks;
		}

		// A pass, as nothing is wrong, but one that says so.
		CheckResult notTried(const std::string& name, const std::string& reason) {
			return {.name = "NOT TRIED: " + name, .isPassed = true, .detail = reason};
		}

		std::string listOf(const std::vector<Step>& steps) {
			std::string text;
			for (const Step step : steps) {
				text += (text.empty() ? "" : ", ") + std::to_string(step);
			}
			return text.empty() ? "never" : text;
		}

		// As many as may be under way at once, in batches of a step's budget.
		constexpr auto kChunksAlone = static_cast<std::size_t>(Budgets::ofPlay().chunks * Budgets::ofPlay().span);

		CheckResult tooFewChunks(const std::string& name, std::size_t has, std::size_t needed) {
			return {
				.name = name, .detail = "the country has " + std::to_string(has) + " chunks for it, and it needs " + std::to_string(needed)
			};
		}

		// A play's first wall, with 12 chunks asked in the step before it or in its own.
		CheckResult
		checkWallFirst(const std::string& name, const VariantEntry& entry, const CountryMap& map, const Play& play, bool isBefore) {
			const std::vector<std::int32_t> chunks = chunksNotIn(map, play, kChunksAlone);
			if (chunks.size() < kChunksAlone) {
				return tooFewChunks(name, chunks.size(), kChunksAlone);
			}
			const Budgets		budgets = Budgets::ofPlay();
			const std::uint32_t wall = play.structures.front().id;
			const Step			wallAt = isBefore ? 1 : 0;
			constexpr Step		kSteps = 40;
			const Told			told = tellOf(entry, map, play, budgets, kSteps, [&](Step step) {
				 Requests requests;
				 if (step == 0) {
					 requests.chunksIn = chunks;
				 }
				 if (step == wallAt) {
					 requests.structures = {wall};
				 }
				 return requests;
			 });

			std::vector<std::string> faults;
			if (const std::vector<Step> landed = told.landedAt(AskKind::Structure, wall); landed != std::vector<Step>{wallAt + 1}) {
				faults.push_back("the wall was asked at step " + std::to_string(wallAt) + " and landed at " + listOf(landed));
			}
			const auto chunksLanded =
				std::ranges::count_if(told.landings, [](const auto& each) { return each.second.kind == AskKind::ChunkIn; });
			if (chunksLanded != static_cast<std::ptrdiff_t>(chunks.size())) {
				faults.push_back(std::to_string(chunksLanded) + " chunks landed of " + std::to_string(chunks.size()));
			}
			const auto gaveWay = std::ranges::count_if(told.patches, [](const PatchRecord& patch) {
				return patch.startedAt == 0 && patch.structures == 0 && patch.chunksIn > 0 && patch.time.elapsedSeconds() > 0.0;
			});
			if (gaveWay != (isBefore ? 1 : 0)) {
				faults.push_back("the patch that gave way is " + std::to_string(gaveWay) + " times on the books");
			}
			const WorkSums work = sumWork(budgets, told.patches, {});
			faults.insert(faults.end(), work.faults.begin(), work.faults.end());
			return resultOf(name, faults, std::to_string(chunks.size()) + " chunks in " + std::to_string(told.patches.size()) + " patches");
		}

		struct ChunksAsked {
			Step		at;
			std::size_t count;
		};

		// A play's first walls at these steps, each of which has to land in its own time. The chunks have to land in the order they
		// were asked, and those of a patch of chunks alone with one of the four patches with walls that come next (VersionMesh.h).
		CheckResult checkChunksAmongWalls(
			const std::string&				name,
			const VariantEntry&				entry,
			const CountryMap&				map,
			const Play&						play,
			const std::vector<ChunksAsked>& waves,
			const std::vector<Step>&		wallsAt
		) {
			if (play.structures.size() < wallsAt.size()) {
				return notTried(
					name,
					"it needs " + std::to_string(wallsAt.size()) + " walls, and the play has " + std::to_string(play.structures.size())
				);
			}
			std::size_t count = 0;
			for (const ChunksAsked& wave : waves) {
				count += wave.count;
			}
			const std::vector<std::int32_t> chunks = chunksNotIn(map, play, count);
			if (chunks.size() < count) {
				return tooFewChunks(name, chunks.size(), count);
			}
			const Budgets  budgets = Budgets::ofPlay();
			constexpr Step kAfter = 40;
			const Told	   told = tellOf(entry, map, play, budgets, wallsAt.back() + kAfter, [&](Step step) {
				Requests	requests;
				std::size_t next = 0;
				for (const ChunksAsked& wave : waves) {
					for (std::size_t each = 0; each < wave.count; ++each, ++next) {
						if (wave.at == step) {
							requests.chunksIn.push_back(chunks[next]);
						}
					}
				}
				for (std::size_t wall = 0; wall < wallsAt.size(); ++wall) {
					if (wallsAt[wall] == step) {
						requests.structures.push_back(play.structures[wall].id);
					}
				}
				return requests;
			});

			std::vector<std::string> faults;
			for (std::size_t wall = 0; wall < wallsAt.size(); ++wall) {
				const std::vector<Step> landed = told.landedAt(AskKind::Structure, play.structures[wall].id);
				if (landed != std::vector<Step>{wallsAt[wall] + 1}) {
					faults.push_back("the wall asked at step " + std::to_string(wallsAt[wall]) + " landed at " + listOf(landed));
				}
			}
			std::vector<std::int32_t> landedChunks;
			std::vector<Step>		  chunkSteps;
			for (const auto& [step, landing] : told.landings) {
				if (landing.kind == AskKind::ChunkIn) {
					landedChunks.push_back(static_cast<std::int32_t>(landing.id));
					chunkSteps.push_back(step);
				}
			}
			if (landedChunks != chunks) {
				faults.push_back(std::to_string(landedChunks.size()) + " chunks landed, or not in the order they were asked");
			}

			std::vector<PatchRecord> withWalls;
			std::ranges::copy_if(told.patches, std::back_inserter(withWalls), [](const PatchRecord& patch) {
				return patch.structures > 0;
			});
			std::ranges::sort(withWalls, {}, &PatchRecord::startedAt);
			const auto landedBy = [&](Step step) {
				return std::ranges::count_if(chunkSteps, [step](Step at) { return at <= step; });
			};
			std::int64_t triedPatches = 0;
			for (const PatchRecord& alone : told.patches) {
				if (alone.structures > 0) {
					continue;
				}
				const auto first = std::ranges::upper_bound(withWalls, alone.startedAt, {}, &PatchRecord::startedAt);
				if (std::distance(first, withWalls.end()) < static_cast<std::ptrdiff_t>(budgets.span)) {
					continue;
				}
				++triedPatches;
				const Step last = (first + static_cast<std::ptrdiff_t>(budgets.span) - 1)->landedAt;
				const auto landed = landedBy(last) - landedBy(alone.startedAt);
				if (landed < alone.chunksIn) {
					faults.push_back(
						"of " + std::to_string(alone.chunksIn) + " chunks begun at step " + std::to_string(alone.startedAt) + ", " +
						std::to_string(landed) + " were in after " + std::to_string(budgets.span) + " patches with walls"
					);
				}
			}
			if (triedPatches == 0) {
				faults.emplace_back("no patch of chunks alone had enough walls after it to tell");
			}
			const WorkSums work = sumWork(budgets, told.patches, {});
			faults.insert(faults.end(), work.faults.begin(), work.faults.end());
			return resultOf(name, faults, std::to_string(wallsAt.size()) + " walls, chunks in at steps " + listOf(chunkSteps));
		}

		// A play's walls with nothing there before them, and ground of our own in the middle of the nearest chunks with water, so
		// that a chunk's water comes and goes when a check says. Felling and what stands on the ground cost no steps in it.
		struct WetPlay {
			Play					  play;
			std::vector<std::int32_t> wet;
			std::vector<std::int32_t> others; // the nearest that aren't among those
			Budgets					  budgets = Budgets::ofPlay();

			std::uint32_t groundOn(std::size_t at) const { return static_cast<std::uint32_t>(play.grounds.size() - wet.size() + at); }
		};
		WetPlay wetPlayOf(const CountryMap& map, const Play& like, std::size_t wetCount) {
			WetPlay made{.play = like, .wet = {}, .others = {}};
			made.play.chunksBefore.clear();
			made.play.groundsBefore.clear();
			constexpr std::int64_t kNoLimit = 1'000'000;
			made.budgets.solids = kNoLimit;
			made.budgets.removals = kNoLimit;
			const std::vector<CountryChunk>& all = map.country().chunks;
			for (std::int32_t chunk = 0; chunk < static_cast<std::int32_t>(all.size()); ++chunk) {
				const CountryChunk& at = all[static_cast<std::size_t>(chunk)];
				if (at.water.empty() || made.wet.size() == wetCount) {
					if (made.others.size() < kChunksAlone) {
						made.others.push_back(chunk);
					}
					continue;
				}
				made.wet.push_back(chunk);
				made.play.grounds.push_back(
					{.id = static_cast<std::uint32_t>(made.play.grounds.size()),
					 .mover = 0,
					 .number = static_cast<std::uint32_t>(made.wet.size()),
					 .centre = at.middle,
					 .outline = nav::globe::groundRound(map.country().planet, at.middle, kGroundMeters),
					 .chunks = {chunk}}
				);
			}
			return made;
		}
		// Why a check on such a play can't be made, if it can't.
		std::optional<CheckResult> whyNotWet(const std::string& name, const WetPlay& made, std::size_t wetCount) {
			if (made.play.walkers.empty()) {
				return notTried(name, "the play has no colonist to ask for ground");
			}
			if (made.wet.size() < wetCount) {
				return notTried(
					name,
					"it needs " + std::to_string(wetCount) + " chunks with water, and the country has " + std::to_string(made.wet.size())
				);
			}
			if (made.wet.size() + made.others.size() < kChunksAlone) {
				return tooFewChunks(name, made.wet.size() + made.others.size(), kChunksAlone);
			}
			return std::nullopt;
		}

		// Ground asked with a wall, on a chunk whose water is on its way out in the last batch of a wave. The mesh at the end is
		// right even if the water was in twice for a while, so that is told by the order they land in.
		CheckResult checkWaterAgain(const VariantEntry& entry, const CountryMap& map, const Play& like) {
			const std::string name = "a chunk's water isn't in twice while it goes and comes";
			const WetPlay	  made = wetPlayOf(map, like, 1);
			if (const auto why = whyNotWet(name, made, 1)) {
				return *why;
			}
			std::vector<std::int32_t> chunks(made.others.begin(), made.others.begin() + static_cast<std::ptrdiff_t>(kChunksAlone - 1));
			chunks.push_back(made.wet.front());
			const std::uint32_t ground = made.groundOn(0);
			constexpr Step		kOutAt = 20;
			constexpr Step		kSteps = 60;
			const Told			told = tellOf(entry, map, made.play, made.budgets, kSteps, [&](Step step) {
				 Requests requests;
				 if (step == 0) {
					 requests.chunksIn = chunks;
				 } else if (step == kOutAt) {
					 requests.chunksOut = chunks;
				 } else if (step == kOutAt + 1) {
					 requests.grounds = {ground};
					 requests.chunksReached = {made.wet.front()};
					 requests.structures = {made.play.structures.front().id};
				 }
				 return requests;
			 });

			const std::vector<Step>	 groundAt = told.landedAt(AskKind::Ground, ground);
			const std::vector<Step>	 goneAt = told.landedAt(AskKind::ChunkOut, static_cast<std::uint32_t>(made.wet.front()));
			std::vector<std::string> faults;
			if (groundAt.size() != 1 || goneAt.size() != 1 || goneAt.front() > groundAt.front()) {
				faults.emplace_back("the ground landed before the water it brings again had gone");
			}
			if (!told.isAsMadeFresh) {
				faults.emplace_back("the mesh isn't what one made fresh is");
			}
			const WorkSums work = sumWork(made.budgets, told.patches, {});
			faults.insert(faults.end(), work.faults.begin(), work.faults.end());
			return resultOf(name, faults, "ground in at step " + listOf(groundAt) + ", the old water gone at " + listOf(goneAt));
		}

		// Ground that rests on two batches of chunks that are out, where there is room for one more, and a wall asked in the step
		// after it. This is how it is and not how it should be: the wall isn't looked at while the ground is held, and then waits
		// for its patch. In place, the wall would land two steps sooner.
		CheckResult checkHeldGround(const VariantEntry& entry, const CountryMap& map, const Play& like) {
			const std::string name = "known limit: a wall asked while ground is held for room lands after that ground";
			const WetPlay	  made = wetPlayOf(map, like, 2);
			if (const auto why = whyNotWet(name, made, 2)) {
				return *why;
			}
			// One in the first batch and one in the second.
			std::vector<std::int32_t> chunks(made.others.begin(), made.others.begin() + static_cast<std::ptrdiff_t>(kChunksAlone - 2));
			chunks.insert(chunks.begin(), made.wet.front());
			chunks.insert(chunks.begin() + static_cast<std::ptrdiff_t>(made.budgets.chunks), made.wet.back());
			const std::uint32_t wall = made.play.structures.front().id;
			constexpr Step		kGroundAt = 1;
			constexpr Step		kWallAt = 2;
			constexpr Step		kGroundIn = 6; // begun at 2, as soon as there is room for its six chunks
			constexpr Step		kWallIn = 7;
			constexpr Step		kSteps = 40;
			const Told			told = tellOf(entry, map, made.play, made.budgets, kSteps, [&](Step step) {
				 Requests requests;
				 if (step == 0) {
					 requests.chunksIn = chunks;
				 } else if (step == kGroundAt) {
					 requests.grounds = {made.groundOn(0), made.groundOn(1)};
					 requests.chunksReached = made.wet;
				 } else if (step == kWallAt) {
					 requests.structures = {wall};
				 }
				 return requests;
			 });

			std::vector<std::string> faults;
			const auto				 shouldLand = [&](const std::string& what, const std::vector<Step>& landed, Step at) {
				  if (landed != std::vector<Step>{at}) {
					  faults.push_back(what + " landed at step " + listOf(landed) + ", and not at " + std::to_string(at));
				  }
			};
			shouldLand("the first ground", told.landedAt(AskKind::Ground, made.groundOn(0)), kGroundIn);
			shouldLand("the second ground", told.landedAt(AskKind::Ground, made.groundOn(1)), kGroundIn);
			shouldLand("the wall", told.landedAt(AskKind::Structure, wall), kWallIn);
			const HoldCounts& holds = told.counts.holds;
			if (holds.steps != 1 || holds.wallsHeld != 0 || holds.wallsAsked != 1) {
				faults.emplace_back("the columns should say 1 step held, no wall held, and 1 asked meanwhile");
			}
			if (!told.isAsMadeFresh) {
				faults.emplace_back("the mesh isn't what one made fresh is");
			}
			const WorkSums work = sumWork(made.budgets, told.patches, {});
			faults.insert(faults.end(), work.faults.begin(), work.faults.end());
			return resultOf(
				name,
				faults,
				std::to_string(holds.steps) + " steps held, " + std::to_string(holds.wallsHeld) + " walls held, " +
					std::to_string(holds.wallsAsked) + " asked meanwhile"
			);
		}

		// Flat ground and boxes on it, by metres east and south.
		class SmallMesh {
		  public:
			explicit SmallMesh(double halfMeters)
				: planet(6'371'000'000),
				  frame(planet, placeAtLatitudeLongitude(planet, 40.0, 10.0)) {
				auto first = std::make_shared<KindMesh>(
					planet, geometry::globe::KindMeshArgs{.componentOpenTags = {}, .hasSparseGround = true, .isInVersions = true}
				);
				first->finish({}, *workspace);
				PatchEdits ground;
				ground.adds.push_back(box(glm::dvec2(-halfMeters), glm::dvec2(halfMeters)));
				ground.adds.back().blocked = false;
				ground.adds.back().provenanceId = nav::kProvenanceBorder;
				bare = made(first, ground).first;
			}

			Place	   at(double east, double south) const { return frame.toPlace(glm::dvec2(east, south)); }
			NavOutline box(const glm::dvec2& low, const glm::dvec2& high) const {
				return {
					.ring = {at(low.x, low.y), at(high.x, low.y), at(high.x, high.y), at(low.x, high.y)},
					.blocked = true,
					.provenanceId = 900'001
				};
			}

			std::pair<MeshVersion, PatchReport> made(const MeshVersion& base, const PatchEdits& edits) const {
				std::shared_ptr<KindMesh> next = base->fork(workspace);
				PatchReport				  report = next->patchGround(edits);
				if (report.refused != 0) {
					throw std::logic_error("a small mesh refused an outline");
				}
				next->refreshWidths();
				next->finish(report, *workspace);
				return {std::move(next), std::move(report)};
			}
			MeshVersion with(const std::vector<NavOutline>& walls) const {
				PatchEdits edits;
				edits.adds = walls;
				return made(bare, edits).first;
			}

			const MeshVersion& ground() const { return bare; }

		  private:
			Planet						   planet;
			Frame						   frame;
			std::shared_ptr<KindWorkspace> workspace = std::make_shared<KindWorkspace>();
			MeshVersion					   bare;
		};

		// One route over a mesh that changes: asked at step 1, begun at step 2, and landed from step 3.
		struct Asked {
			std::function<MeshVersion(Step)>   versionAt;
			std::function<std::uint64_t(Step)> openedAt; // how often something had
		};
		std::pair<RouteReply, SearchCounts> answerOver(const RouteRequest& route, const Asked& asked) {
			WaitClock	  waits;
			std::uint64_t opened = 0;
			VersionRoutes routes(
				VersionRoutes::Args{
					.budgets = Budgets::ofPlay(),
					.waits = waits,
					.beliefOf = [](Traveller) { return geometry::nav::BeliefFilter{}; },
					.openingsFor = [&opened](Traveller) { return opened; },
					.isComing = [](const RouteRequest&, const Place&) { return false; }
				}
			);
			constexpr Step kMost = 100;
			for (Step step = 1; step < kMost; ++step) {
				const MeshVersion newest = asked.versionAt(step);
				opened = asked.openedAt(step);
				routes.land(step, newest);
				routes.begin(step, newest);
				if (step == 1) {
					routes.ask(route, newest);
				}
				if (std::vector<RouteReply> answers = routes.takeAnswers(); !answers.empty()) {
					return {std::move(answers.front()), routes.counts()};
				}
			}
			throw std::logic_error("a route over a small mesh had no answer");
		}

		std::string textOf(const RouteReply& reply) {
			return std::string(reply.outcome == nav::RouteOutcome::Routed ? "a way" : "no way") + " after " +
				   std::to_string(reply.restarts) + " restarts";
		}

		CheckResult checkNoWay() {
			const SmallMesh mesh(50.0);
			// With a slit nobody fits through, as a goal shut in altogether is told from the labels and never searched for.
			std::vector<NavOutline> walls{
				mesh.box({17.0, -3.0}, {23.0, -2.7}),
				mesh.box({17.0, 2.7}, {23.0, 3.0}),
				mesh.box({22.7, -3.0}, {23.0, 3.0}),
				mesh.box({17.0, -3.0}, {17.3, 2.5}),
			};
			const MeshVersion shut = mesh.with(walls);
			walls.pop_back();
			const MeshVersion  open = mesh.with(walls);
			const RouteRequest route{.start = mesh.at(-20.0, 0.0), .goals = {mesh.at(20.0, 0.0)}, .isHopeless = true};

			std::vector<std::string> faults;
			const auto expect = [&](const char* what, const Asked& asked, bool isRouted, std::uint32_t restarts, std::uint64_t version) {
				const RouteReply reply = answerOver(route, asked).first;
				if ((reply.outcome == nav::RouteOutcome::Routed) != isRouted || reply.restarts != restarts || reply.version != version) {
					faults.push_back(std::string(what) + ": " + textOf(reply));
				}
			};
			expect(
				"a wall gone while it was searched",
				{[&](Step step) { return step <= 2 ? shut : open; }, [](Step step) { return step <= 2 ? 0U : 1U; }},
				true,
				1,
				open->epoch()
			);
			expect("nothing opened", {[&](Step) { return shut; }, [](Step) { return 0U; }}, false, 0, shut->epoch());
			expect(
				"something else opens at every step", {[&](Step) { return shut; }, [](Step step) { return step; }}, false, 1, shut->epoch()
			);
			return resultOf("\"no way\" is asked again once, if something opened", faults, "3 cases");
		}

		CheckResult checkClosedWays() {
			const SmallMesh	   mesh(50.0);
			const RouteRequest route{.start = mesh.at(-20.0, 0.0), .goals = {mesh.at(20.0, 0.0)}};
			const MeshVersion  bare = mesh.ground();

			std::vector<std::string> faults;
			const auto				 landOn = [&](const MeshVersion& later) {
				  return answerOver(route, {[&, later](Step step) { return step <= 2 ? bare : later; }, [](Step) { return 0U; }});
			};
			const auto expect = [&](const char* what, const NavOutline& wall, bool isAskedAgain) {
				const MeshVersion later = mesh.with({wall});
				const RouteReply  reply = landOn(later).first;
				if (reply.outcome != nav::RouteOutcome::Routed || reply.restarts != (isAskedAgain ? 1U : 0U) ||
					reply.version != (isAskedAgain ? later : bare)->epoch()) {
					faults.push_back(std::string(what) + ": " + textOf(reply));
				}
				return later;
			};
			const MeshVersion farOff = expect("a tree 30 m off", mesh.box({-0.25, 30.0}, {0.25, 30.5}), false);
			expect("a wall across it", mesh.box({-0.2, -5.0}, {0.2, 20.0}), true);
			expect("a wall 10 cm beside it", mesh.box({-0.2, 0.1}, {0.2, 20.0}), true);
			expect("a wall 40 cm beside it", mesh.box({-0.2, 0.4}, {0.2, 20.0}), false);

			// Else the first case shows nothing.
			const auto cornersUnder = [&](const KindMesh& on) {
				const auto		   triangle = static_cast<std::size_t>(on.locate(mesh.at(-10.0, 0.0)));
				std::vector<Place> corners;
				for (const std::uint32_t corner : on.triangles()[triangle].v) {
					corners.push_back(on.vertices()[corner]);
				}
				std::ranges::sort(corners);
				return corners;
			};
			if (cornersUnder(*bare) == cornersUnder(*farOff)) {
				faults.emplace_back("the tree far off should change the triangles under the way");
			}

			// Each shuts the shortest way round the other.
			const MeshVersion south = mesh.with({mesh.box({-0.2, -5.0}, {0.2, 30.0})});
			const MeshVersion north = mesh.with({mesh.box({-0.2, -30.0}, {0.2, 5.0})});
			const auto [reply, counts] =
				answerOver(route, {[&](Step step) { return step % 2 == 0 ? south : north; }, [](Step) { return 0U; }});
			if (reply.outcome != nav::RouteOutcome::Routed || reply.restarts != VersionRoutes::kMostRestarts || counts.closedAtCap != 1) {
				faults.push_back(
					"a wall that moves at every step: " + textOf(reply) + ", at the cap " + std::to_string(counts.closedAtCap)
				);
			}
			return resultOf("a way is asked again where it is closed or too narrow, nowhere else, and not for ever", faults, "5 cases");
		}

		CheckResult checkCopying() {
			constexpr double	  kHalf = 100.0;
			constexpr std::size_t kTilesAcross = 10;
			constexpr double	  kTileHalf = kHalf / kTilesAcross;
			constexpr double	  kReach = 0.9 * kTileHalf; // from the middle of a tile to where a box may begin
			constexpr std::size_t kEach = 12;				// boxes on a tile
			constexpr std::size_t kTiles = kTilesAcross * kTilesAcross;
			constexpr int		  kPatches = 1000;
			constexpr double	  kMostGrowth = 1.5; // it is 1.2, and 2.8 with ids in the game's order
			struct Box {
				geometry::nav::RingId ring;
				glm::dvec2			  low;
			};
			const SmallMesh	 mesh(kHalf);
			std::mt19937	 random(5);
			MeshVersion		 newest = mesh.ground();
			std::vector<Box> standing;
			std::int64_t	 copied = 0;
			std::int64_t	 changed = 0;
			const auto		 anywhere = [&random](const glm::dvec2& middle) {
				  const auto part = [&random] {
					  return static_cast<double>(random()) * 0x1.0p-32 * 2.0 - 1.0;
				  };
				  const double east = part();
				  return middle + glm::dvec2(east, part()) * kReach;
			};
			const auto patch = [&](const std::vector<glm::dvec2>& lows, const std::vector<geometry::nav::RingId>& removes) {
				PatchEdits edits;
				edits.removes = removes;
				for (const glm::dvec2& low : lows) {
					edits.adds.push_back(mesh.box(low, low + glm::dvec2(0.5)));
				}
				auto [next, report] = mesh.made(newest, edits);
				for (std::size_t each = 0; each < lows.size(); ++each) {
					standing.push_back({report.added[each], lows[each]});
				}
				newest = std::move(next);
				copied += newest->shares().copiedBytes();
				changed += static_cast<std::int64_t>(report.changes.size());
			};
			const auto middleOf = [](std::size_t tile) {
				return glm::dvec2(2 * (tile % kTilesAcross) + 1, 2 * (tile / kTilesAcross) + 1) * kTileHalf - kHalf;
			};
			// What stands on some tiles goes and as many boxes as given come on each, as where someone walks.
			const auto renew = [&](const std::vector<std::pair<std::size_t, std::size_t>>& tiles) {
				std::vector<geometry::nav::RingId> removes;
				std::vector<glm::dvec2>			   lows;
				for (const auto& [tile, count] : tiles) {
					const glm::dvec2 middle = middleOf(tile);
					std::erase_if(standing, [&](const Box& box) {
						const glm::dvec2 off = box.low - middle;
						const bool		 isOnIt = std::max(std::abs(off.x), std::abs(off.y)) < kTileHalf;
						if (isOnIt) {
							removes.push_back(box.ring);
						}
						return isOnIt;
					});
					for (std::size_t each = 0; each < count; ++each) {
						lows.push_back(anywhere(middle));
					}
				}
				patch(lows, removes);
			};
			const auto renewAll = [&] {
				copied = 0;
				changed = 0;
				for (std::size_t tile = 0; tile < kTiles; ++tile) {
					renew({{tile, kEach}});
				}
				return static_cast<double>(copied) / static_cast<double>(changed);
			};
			renewAll();
			const double early = renewAll();
			// Two places far apart in each, and more or less on them than before.
			for (int each = 0; each < kPatches; ++each) {
				const std::size_t first = random() % kTiles;
				const std::size_t second = (first + kTiles / 2) % kTiles;
				const std::size_t count = random() % (3 * kEach);
				renew({{first, count}, {second, random() % (3 * kEach)}});
			}
			const double			 late = renewAll();
			std::vector<std::string> faults;
			if (late > kMostGrowth * early) {
				faults.emplace_back("a patch copies more the longer it goes on");
			}
			if (const std::string fault = newest->validate(); !fault.empty()) {
				faults.push_back(fault);
			}
			return resultOf(
				"a patch copies no more after much has come and gone",
				faults,
				std::to_string(early) + " bytes for each triangle changed at first, and " + std::to_string(late) + " later"
			);
		}

		std::vector<CheckResult> tellCopies(const std::string& what, const CopyCounts& copies, std::int64_t trianglesChanged) {
			std::vector<std::pair<std::string, geometry::globe::CopiedPages>> arrays(copies.byArray.begin(), copies.byArray.end());
			std::ranges::sort(arrays, std::ranges::greater{}, [](const auto& each) { return each.second.bytes(); });
			std::vector<CheckResult> told;
			std::int64_t			 found = copies.forkBytes;
			for (const auto& [name, pages] : arrays) {
				found += pages.bytes();
				told.push_back(
					{.name = what + ", " + name,
					 .isPassed = true,
					 .detail = std::to_string(pages.bytes()) + " bytes, " + std::to_string(pages.leaves) + " leaves of " +
							   std::to_string(pages.leafBytes) + ", " + std::to_string(pages.branches) + " branches of " +
							   std::to_string(pages.branchBytes)}
				);
			}
			told.push_back(
				{.name = what + ", all",
				 .isPassed = true,
				 .detail = std::to_string(copies.allBytes) + " bytes, " + std::to_string(copies.forkBytes) +
						   " of them lists of branches, " + std::to_string(copies.allBytes - found) + " not found; " +
						   std::to_string(trianglesChanged) + " triangles changed; at most " + std::to_string(copies.mostBytes) +
						   " bytes in all versions"}
			);
			return told;
		}

		// One box of many goes and another comes a little way off, again and again.
		std::vector<CheckResult> tellSwaps() {
			constexpr double		kHalf = 100.0;
			constexpr double		kApart = 6.0;
			constexpr double		kSize = 0.5;
			constexpr int			kSwaps = 1000;
			const SmallMesh			mesh(kHalf + kApart);
			std::vector<glm::dvec2> spots;
			std::vector<NavOutline> boxes;
			for (double south = -kHalf; south < kHalf; south += kApart) {
				for (double east = -kHalf; east < kHalf; east += kApart) {
					spots.emplace_back(east, south);
					boxes.push_back(mesh.box(spots.back(), spots.back() + glm::dvec2(kSize)));
				}
			}
			PatchEdits first;
			first.adds = boxes;
			auto [newest, report] = mesh.made(mesh.ground(), first);
			std::vector<geometry::nav::RingId> standing = report.added;
			std::mt19937					   random(5);
			CopyCounts						   copies;
			std::int64_t					   changed = 0;
			for (int swap = 0; swap < kSwaps; ++swap) {
				const std::size_t which = random() % spots.size();
				const glm::dvec2  low = spots[which] + glm::dvec2(random() % 4, random() % 4);
				PatchEdits		  edits;
				edits.removes = {standing[which]};
				edits.adds = {mesh.box(low, low + glm::dvec2(kSize))};
				auto [next, swapped] = mesh.made(newest, edits);
				copies.add(*next, *newest, next->shares().copiedBytes());
				changed += static_cast<std::int64_t>(swapped.changes.size());
				standing[which] = swapped.added.front();
				newest = std::move(next);
			}
			return tellCopies(std::to_string(kSwaps) + " swaps", copies, changed);
		}

	} // namespace

	std::vector<CheckResult>
	checkVersions(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets, int slowSearchPart) {
		std::vector<CheckResult> results;
		if (!play.structures.empty()) {
			results.push_back(checkWallFirst("a wall doesn't wait for chunks asked before it", entry, map, play, true));
			results.push_back(checkWallFirst("a wall takes no longer for the chunks asked with it", entry, map, play, false));
			results.push_back(checkChunksAmongWalls(
				"12 chunks go in among walls that keep coming, first asked first",
				entry,
				map,
				play,
				{{.at = 0, .count = 12}},
				{1, 2, 3, 4, 5, 6}
			));
			// The first wall leaves a batch of one chunk behind, and those made after it are one fewer for that.
			results.push_back(checkChunksAmongWalls(
				"chunks behind a small batch wait for no more than four patches",
				entry,
				map,
				play,
				{{.at = 0, .count = 4}, {.at = 1, .count = 11}},
				{1, 5, 6, 7, 8, 9}
			));
			results.push_back(checkWaterAgain(entry, map, play));
			results.push_back(checkHeldGround(entry, map, play));
		} else {
			results.push_back(notTried("chunks and ground that wait for each other and for walls", "the play has no walls"));
		}
		if (play.scenario.kind == Kind::Walls) {
			results.push_back(checkNoWay());
			results.push_back(checkClosedWays());
			results.push_back(checkCopying());
		}
		if (play.scenario.isSmoke) {
			results.push_back(checkPlay(entry, map, play, budgets));
			Budgets slow = budgets;
			slow.search = std::max<std::int64_t>(2, budgets.search / slowSearchPart);
			results.push_back(checkPlay(entry, map, play, slow));
		}
		return results;
	}

	std::vector<CheckResult> countCopies(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets) {
		std::vector<CheckResult> results = tellSwaps();
		WaitClock				 waits;
		const auto				 variant = entry.make({.map = map, .play = play, .waits = waits, .budgets = budgets, .keeps = Kept::Few});
		variant->prepare();
		variant->takeLandings();
		Stage		 stage(play, false);
		const Steps	 steps(play, budgets);
		const auto	 ticks = static_cast<Tick>(play.world.size());
		std::int64_t changed = 0;
		Tick		 tick = 0;
		for (Step step = 0; tick < ticks; ++step) {
			Requests requests;
			for (; tick < std::min(ticks, steps.ticksUntil(step)); ++tick) {
				stage.advance(tick, requests);
			}
			variant->beginStep(step, requests);
			for (const Landing& landing : variant->takeLandings()) {
				if (landing.kind == AskKind::Ground && !landing.isDropped) {
					stage.landed(landing.id);
				}
			}
			variant->endStep();
			for (const PatchRecord& patch : variant->takePatches()) {
				changed += patch.trianglesChanged;
			}
		}
		VersionCounts counts;
		variant->takeVersionCounts(counts);
		const std::vector<CheckResult> told = tellCopies("the play", counts.copies, changed);
		results.insert(results.end(), told.begin(), told.end());
		return results;
	}

} // namespace prototype
