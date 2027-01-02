#include "WorkRowStats.h"

#include "ClaimIndex.h"
#include "ColonyMembership.h"
#include "EntityPosition.h"
#include "GoalTaskRegistry.h"
#include "GoalWorkRow.h"
#include "InventoryMass.h"
#include "LoosePileIndex.h"
#include "Ownership.h"
#include "WhereItGoes.h"
#include "WorkPriorities.h"
#include "World.h"
#include "components/DecisionTrace.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Packaged.h"
#include "components/PlayerControlled.h"
#include "components/ResourceStack.h"
#include "components/SourceReachMemo.h"
#include "components/StorageConfiguration.h"
#include "components/StructureBlueprint.h"
#include "components/Task.h"
#include "components/UniqueItem.h"
#include "components/WorkQueue.h"
#include "systems/AIDecisionSystem.h"
#include "systems/ActionSystem.h"
#include "systems/ColonyStock.h"
#include "systems/GoalSystemHelpers.h"
#include "systems/NavigationSystem.h"
#include "systems/StorageGoalSystem.h"
#include "systems/UseRoom.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/WorkRows.h>

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <variant>

namespace ecs {

	namespace {

		using RowHandle = assets::EntryHandle<assets::WorkRow>;
		using WorkHandle = assets::EntryHandle<assets::WorkEntry>;

		[[nodiscard]] bool bringsGoods(const GoalTask& child) {
			return child.type == GoalType::Haul || child.type == GoalType::Harvest;
		}

		/// The library's entry for each way a goal is worked; not valid for one it has none for, whose work is not counted,
		/// since nobody could do it.
		class WorkKinds {
		  public:
			explicit WorkKinds(const assets::EntryLibrary& entryLibrary)
				: library(entryLibrary) {}

			[[nodiscard]] WorkHandle forGoal(assets::WorkGoal goal) const {
				return first([&](const assets::WorkEntry& work) { return work.goal == goal; });
			}
			[[nodiscard]] WorkHandle forMark(assets::EntryHandle<assets::MarkEntry> kind) const {
				return first([&](const assets::WorkEntry& work) {
					return work.goal == assets::WorkGoal::Marked && work.mark.has_value() && work.mark->handle == kind;
				});
			}
			[[nodiscard]] WorkHandle carriedIn() const {
				return first([](const assets::WorkEntry& work) { return work.sourceCarried; });
			}
			/// A haul from a loose pile, or from a storage container.
			[[nodiscard]] WorkHandle haulFrom(assets::CandidateSource source) const {
				return first([&](const assets::WorkEntry& work) {
					return work.goal == assets::WorkGoal::Haul && work.source.has_value() &&
						   std::ranges::any_of(library.queries[work.source->handle.index].from, [&](const assets::FromRow& row) {
							   return row.source == source;
						   });
				});
			}

		  private:
			template <typename Matches>
			[[nodiscard]] WorkHandle first(Matches&& matches) const {
				const auto found = std::ranges::find_if(library.work, matches);
				return found != library.work.end() ? WorkHandle{static_cast<uint32_t>(found - library.work.begin())} : WorkHandle{};
			}

			const assets::EntryLibrary& library;
		};

		/// The reason of several pieces of work together (WorkStall).
		class FirstStall {
		  public:
			/// False once no other piece could change it.
			bool add(const WorkStallReason& piece) {
				if (piece.stall == WorkStall::EveryoneBusy) {
					reason = piece;
					return false;
				}
				if (piece.stall == WorkStall::NobodyAllowed) {
					forbidden = true;
				} else if (reason.stall == WorkStall::None || piece.stall < reason.stall) {
					reason = piece;
				} else if (piece.stall == reason.stall) {
					reason.missing.insert(reason.missing.end(), piece.missing.begin(), piece.missing.end());
				}
				return true;
			}

			[[nodiscard]] WorkStallReason take() {
				if (reason.stall == WorkStall::None && forbidden) {
					reason.stall = WorkStall::NobodyAllowed;
				}
				std::ranges::sort(reason.missing);
				const auto repeats = std::ranges::unique(reason.missing);
				reason.missing.erase(repeats.begin(), repeats.end());
				return std::move(reason);
			}

		  private:
			WorkStallReason reason;
			bool			forbidden = false;
		};

		/// How near work that waits for `stall` is to being done, the nearest highest: which of several is told where any one of
		/// them would do. One yet to look may take it up at once, as WorkStalls::Standing has it.
		[[nodiscard]] int nearnessOf(WorkStall stall) {
			switch (stall) {
				case WorkStall::NobodyAllowed: return 0;
				case WorkStall::Unseen: return 1;
				case WorkStall::Missing: return 2;
				case WorkStall::Unreachable: return 3;
				case WorkStall::NotReady: return 4;
				case WorkStall::NoRoom: return 5;
				case WorkStall::EveryoneBusy: return 6;
				case WorkStall::YetToLook: return 7;
				case WorkStall::None: break;
			}
			return 0;
		}

		class OpenWorkCounter {
		  public:
			OpenWorkCounter(World& countedWorld, const assets::EntryLibrary& entryLibrary)
				: world(countedWorld),
				  library(entryLibrary),
				  kinds(entryLibrary),
				  reading{.world = countedWorld, .library = entryLibrary, .definitions = definitions, .recipes = assets::RecipeRegistry::Get()} {
				count.open.assign(library.workRows.size(), 0U);
				claims.rebuild(world);
			}

			OpenWorkCount take() {
				gatherCarried();
				gatherStored();
				countMarks();
				countGoals(GoalType::Craft, assets::WorkGoal::Craft);
				countGoals(GoalType::Build, assets::WorkGoal::Build);
				countGoals(GoalType::Deconstruct, assets::WorkGoal::Deconstruct);
				countGoals(GoalType::PlacePackaged, assets::WorkGoal::PlacePackaged);
				countStrips(GoalType::Till, assets::WorkGoal::Till);
				countStrips(GoalType::Sow, assets::WorkGoal::Sow);
				countStrips(GoalType::Reap, assets::WorkGoal::Reap);
				countSeed();
				// What a craft or a build needs of the stock is theirs before a storage container's.
				stockContainers();
				countOwnedHauls();
				return std::move(count);
			}

			/// An item, or a category as a whole, that a storage container is short of its minimum of.
			struct Shortage {
				const GoalTask*		 root = nullptr;
				uint32_t			 item = 0; ///< 0 for a category's
				assets::ItemCategory category = assets::ItemCategory::None;
				uint32_t			 units = 0;
				/// What keeps any from being brought, whatever there is of it; None when nothing does.
				WorkStall stall = WorkStall::None;
				/// What would bring some: its place in the count, and how many that would be asked for.
				struct Piece {
					std::size_t index = 0;
					uint32_t	units = 0;
				};
				std::vector<Piece> pieces;
				/// RefillWait::ways.
				std::vector<std::pair<uint64_t, uint32_t>> ways;
			};

			/// The shortages no goods on their way make up, and in `count` what would bring each (refillWaits).
			std::vector<Shortage> takeRefills(const ClaimIndex& claims) {
				std::vector<Shortage> shortages;
				bool				  gathered = false;
				for (const GoalTask* root : rootsOf(GoalType::Haul)) {
					std::vector<Shortage> lacked = shortagesOf(*root, claims);
					if (lacked.empty()) {
						continue;
					}
					if (root->status == GoalStatus::NowhereToStand) {
						for (Shortage& each : lacked) {
							each.stall = WorkStall::Unreachable;
						}
					} else {
						if (!gathered) {
							gatherCarried();
							gatherPromised();
							gatherStored();
							gathered = true;
						}
						std::vector<Stocking> stockings;
						gatherStockings(*root, stockings);
						for (Shortage& each : lacked) {
							judge(each, stockings, claims);
						}
					}
					std::ranges::move(lacked, std::back_inserter(shortages));
				}
				return shortages;
			}

			[[nodiscard]] const OpenWorkCount& counted() const { return count; }

		  private:
			/// A pile of one item, and what is left of it for other work.
			struct Lying {
				PlaceKey		  key;
				world::WorldPoint at;
				uint32_t		  units = 0;
				bool			  isAwaited = false; // isAwaitedInStorage
			};
			struct Stored {
				EntityID storageContainer = kInvalidEntity;
				PlaceKey key;
				uint8_t	 priority = 0;
				/// What is left of all it holds, its minimum included.
				uint32_t units = 0;
				/// What the count has given to other work, `units` being less for it.
				uint32_t dealt = 0;
			};
			/// Goods in one colonist's hands or pack, and the row he brings them under; none for goods an order left him with.
			struct Load {
				RowHandle row;
				uint32_t  units = 0;
			};
			/// What of an item is coming to a destination: the rows of those holding some, and what it takes of the stock.
			struct Coming {
				std::vector<RowHandle> inHand;
				uint32_t			   taken = 0;
				/// The haul that brings what is taken, and the storage containers it takes from.
				WorkHandle			  haul;
				std::vector<PlaceKey> stores;
				/// In hand and taken together, no more than was wanted.
				uint32_t units = 0;
			};
			/// An item a storage container may be brought.
			struct Stocking {
				const GoalTask* root = nullptr;
				uint32_t		item = 0;
				const GoalTask* cut = nullptr;
				/// What the storage container has of it and wants, read once.
				std::optional<RootNeed> need;
				bool					roomAsked = false;
				Coming					coming;
				bool					opensCut = false;
			};
			using InCategory = std::pair<uint64_t, assets::ItemCategory>;

			/// What the storage container of `root` is short of: each item of its own minimum, then each category.
			[[nodiscard]] std::vector<Shortage> shortagesOf(const GoalTask& root, const ClaimIndex& claims) {
				std::vector<Shortage> shortages;
				const EntityID		  container = root.destinationEntity;
				auto&				  totals = totalsOf[container];
				for (const uint32_t item : root.acceptedDefNameIds) {
					const RootNeed need = goals.rootNeed(world, root.id, item, &totals);
					if (!need.storage.has_value() || need.storage->ownShortage() == 0) {
						continue;
					}
					const uint32_t units = need.storage->ownShortage(arrivingAt(claims, definitions, *need.storage, root.id, item, ClaimExclusion{}));
					if (units > 0) {
						shortages.push_back({.root = &root, .item = item, .units = units});
					}
				}
				if (world.hasComponent<Packaged>(container) || ownerOf(world, container) != kInvalidEntity) {
					return shortages;
				}
				for (const StorageLevel& level : categoriesKept(world, definitions, container, &totals)) {
					const uint32_t units =
						level.categoryShort() > 0 ? level.categoryShort(arrivingAt(claims, definitions, level, root.id, 0, ClaimExclusion{})) : 0U;
					if (units > 0) {
						shortages.push_back({.root = &root, .category = level.category, .units = units});
					}
				}
				return shortages;
			}

			/// Open what would bring what `lack` is short of, as if the stock were for it alone.
			void judge(Shortage& lack, std::vector<Stocking>& stockings, const ClaimIndex& claims) {
				const GoalTask&		   root = *lack.root;
				Stocking			   unknown{.root = &root, .item = lack.item};
				std::vector<Stocking*> choices;
				for (Stocking& each : stockings) {
					if (lack.item != 0 ? each.item == lack.item : needOf(each).storage.has_value() && needOf(each).storage->category == lack.category) {
						choices.push_back(&each);
					}
				}
				// Whether there is room for an item is told though nobody knows of any.
				if (choices.empty() && lack.item != 0) {
					choices.push_back(&unknown);
				}
				struct Choice {
					Stocking* stocking = nullptr;
					Moving	  arriving;
				};
				std::vector<Choice> fitting;
				bool				wanted = false;
				for (Stocking* each : choices) {
					const RootNeed& need = needOf(*each);
					const Moving	arriving = arrivingAt(claims, definitions, *need.storage, root.id, each->item, ClaimExclusion{});
					// One at its own maximum is no way to fill its category.
					if (need.storage->shortage(arriving) == 0) {
						continue;
					}
					wanted = true;
					lack.ways.emplace_back(root.id, each->item);
					if (lack.item == 0 && each->cut != nullptr) {
						lack.ways.emplace_back(each->cut->id, each->item);
					}
					if (need.left(NeedBasis::Stock, arriving) > 0) {
						fitting.push_back({.stocking = each, .arriving = arriving});
					}
				}
				if (fitting.empty()) {
					if (wanted || !hasRoomForSome(root.destinationEntity, lack.category)) {
						lack.stall = WorkStall::NoRoom;
					}
					return;
				}

				struct Before {
					uint32_t			item = 0;
					std::vector<Lying>	lying;
					std::vector<Stored> held;
				};
				std::vector<Before> before;
				for (const Choice& each : fitting) {
					const uint32_t item = each.stocking->item;
					const auto	   held = stored.find(item);
					before.push_back({.item = item, .lying = loosePiles(item), .held = held != stored.end() ? held->second : std::vector<Stored>{}});
				}
				const auto restoreStock = [&] {
					for (const Before& each : before) {
						loosePiles(each.item) = each.lying;
						if (const auto held = stored.find(each.item); held != stored.end()) {
							held->second = each.held;
						}
					}
					dealtOf.clear();
				};
				const auto takeAllPromised = [&] {
					for (const Choice& each : fitting) {
						takePromised(root, each.stocking->item);
					}
				};
				const auto deal = [&](const Choice& each, uint32_t already, uint32_t wanted) {
					const uint32_t item = each.stocking->item;
					const uint32_t room = each.stocking->need->left(
						NeedBasis::Stock, {.ofItem = each.arriving.ofItem, .ofCategory = each.arriving.ofCategory + already}
					);
					Coming coming;
					takeStock(coming, root, item, std::min(room, wanted), destinationRank(priorityOf(root.destinationEntity, item), true));
					return coming;
				};
				// What the stock of them all comes to, which leaves the rest to be cut.
				takeAllPromised();
				uint32_t			  left = lack.units;
				uint32_t			  taken = 0;
				std::vector<uint32_t> together;
				for (const Choice& each : fitting) {
					const uint32_t units = deal(each, taken, left).units;
					together.push_back(units);
					left -= units;
					taken += units;
				}
				// Any of them would do, so each is a haul of its own, dealt as if the others weren't there.
				restoreStock();
				takeAllPromised();
				const std::map<InCategory, uint32_t> promisedOf = dealtOf;
				std::vector<Coming>					 comings;
				for (const Choice& each : fitting) {
					dealtOf = promisedOf;
					comings.push_back(deal(each, 0, lack.units));
				}
				for (std::size_t index = 0; index < fitting.size(); ++index) {
					const Choice&	each = fitting[index];
					const Stocking& stocking = *each.stocking;
					// Any of the cuts would do, so each is asked for all that is left.
					const uint32_t toCut = std::min(
						left,
						stocking.need->left(
							NeedBasis::Stock,
							{.ofItem = each.arriving.ofItem + together[index], .ofCategory = each.arriving.ofCategory + taken}
						)
					);
					const std::size_t first = count.work.size();
					openGoods(root, stocking.item, std::move(comings[index]), root, toCut > 0 ? stocking.cut : nullptr);
					for (std::size_t opened = first; opened < count.work.size(); ++opened) {
						lack.pieces.push_back({.index = opened, .units = count.work[opened].goalId == root.id ? lack.units : toCut});
					}
				}
				restoreStock();
			}

			/// Whether any item of `category`, known or not, could go in `container`: a slot is free, or a stack there has room.
			[[nodiscard]] bool hasRoomForSome(EntityID container, assets::ItemCategory category) const {
				const auto* store = world.getComponent<Inventory>(container);
				return store != nullptr && (store->hasSpace() || std::ranges::any_of(store->items, [&](const ItemStack& stack) {
						   const auto* definition = definitions.getDefinition(stack.defName);
						   return definition != nullptr && definition->category == category && store->addableCount(stack.defName) > 0;
					   }));
			}

			void open(WorkHandle work, const GoalTask& goal, const GoalTask& root) {
				if (work.valid()) {
					openIn({.row = goalWorkRow(reading, {.work = work, .goal = goal, .root = root}), .goalId = goal.id, .rootGoalId = root.id});
				}
			}

			void openIn(OpenWork piece) {
				for (RowHandle above = piece.row; above.valid(); above = library.workRows[above.index].parent) {
					++count.open[above.index];
				}
				count.work.push_back(std::move(piece));
			}

			/// Open what brings `item` to `root`: its haul from stock, its cut (`cut`, null for none), and what is in hand,
			/// which joins the one of those done under its holder's row.
			void openGoods(const GoalTask& root, uint32_t item, Coming coming, const GoalTask& haul, const GoalTask* cut) {
				std::vector<OpenWork> pieces;
				const auto			  add = [&](WorkHandle work, const GoalTask& goal, uint32_t source) {
					   if (work.valid()) {
						   pieces.push_back({
							   .row = goalWorkRow(reading, {.work = work, .goal = goal, .root = root, .item = item, .source = source}),
							   .goalId = goal.id,
							   .rootGoalId = root.id,
							   .item = item,
							   .source = source,
						   });
					   }
				};
				if (coming.taken > 0) {
					add(coming.haul, haul, 0);
				}
				if (!pieces.empty()) {
					pieces.front().stores = std::move(coming.stores);
				}
				if (cut != nullptr) {
					add(kinds.forGoal(assets::WorkGoal::Harvest), *cut, sourceOf(item));
				}
				for (const RowHandle holders : coming.inHand) {
					auto piece = std::ranges::find(pieces, holders, &OpenWork::row);
					if (piece == pieces.end()) {
						pieces.push_back({.row = holders, .goalId = haul.id, .rootGoalId = root.id, .item = item});
						piece = std::prev(pieces.end());
					}
					piece->inHand = true;
				}
				for (OpenWork& piece : pieces) {
					openIn(std::move(piece));
				}
			}

			/// The goals of a type with no parent, by id, so goods in stock go to the same ones every time.
			[[nodiscard]] std::vector<const GoalTask*> rootsOf(GoalType type) {
				std::vector<const GoalTask*> roots;
				goals.forEachGoalOfType(type, [&](const GoalTask& goal) {
					if (!goal.parentGoalId.has_value()) {
						roots.push_back(&goal);
					}
				});
				count.reads.goals += static_cast<uint32_t>(roots.size());
				std::ranges::sort(roots, {}, &GoalTask::id);
				return roots;
			}

			void countMarks() {
				struct MarkRow {
					assets::EntryHandle<assets::MarkEntry> kind;
					uint32_t							   defNameId = 0;
					MarkedFor							   purpose = MarkedFor::Player;
					RowHandle							   row;
				};
				// Marks fall under a row by their kind, their thing, and who asked (the player, a build site, a floor
				// being taken up, a doorway, or a field): a few rows however many marks.
				std::vector<MarkRow> rows;
				goals.forEachGoalOfType(GoalType::Marked, [&](const GoalTask& goal) {
					++count.reads.goals;
					// Nobody knows the thing.
					if (goal.status == GoalStatus::NoSource || !goal.marked.has_value()) {
						return;
					}
					const GoalTask*	 parent = goal.parentGoalId.has_value() ? goals.getGoal(*goal.parentGoalId) : nullptr;
					const GoalTask&	 root = parent != nullptr ? *parent : goal;
					const WorkHandle work = kinds.forMark(goal.marked->kind);
					if (!work.valid()) {
						return;
					}
					const MarkedFor purpose = markedFor(goal);
					auto			known = std::ranges::find_if(rows, [&](const MarkRow& each) {
						  return each.kind == goal.marked->kind && each.defNameId == goal.destinationDefNameId && each.purpose == purpose;
					  });
					if (known == rows.end()) {
						rows.push_back(
							{.kind = goal.marked->kind,
							 .defNameId = goal.destinationDefNameId,
							 .purpose = purpose,
							 .row = goalWorkRow(reading, {.work = work, .goal = goal, .root = root})}
						);
						known = std::prev(rows.end());
					}
					openIn({.row = known->row, .goalId = goal.id, .rootGoalId = root.id});
				});
			}

			void countGoals(GoalType type, assets::WorkGoal worked) {
				const WorkHandle work = kinds.forGoal(worked);
				for (const GoalTask* goal : rootsOf(type)) {
					// A structure whose last bit of work is done keeps its goal until its system next looks.
					const auto* blueprint = world.getComponent<StructureBlueprint>(goal->destinationEntity);
					const bool	finished = (type == GoalType::Deconstruct && blueprint != nullptr && blueprint->workDone <= 0.0F) ||
										  (type == GoalType::Build && blueprint != nullptr && blueprint->phase == StructureBlueprint::BuildPhase::Complete);
					if (finished) {
						continue;
					}
					open(work, *goal, *goal);
					if ((type == GoalType::Craft || type == GoalType::Build) && goal->status != GoalStatus::NowhereToStand) {
						supply(*goal);
					}
				}
			}

			/// The work on a field's strips, which a goal under its own stands for.
			void countStrips(GoalType type, assets::WorkGoal worked) {
				const WorkHandle work = kinds.forGoal(worked);
				goals.forEachGoalOfType(type, [&](const GoalTask& goal) {
					++count.reads.goals;
					const GoalTask* field = goal.parentGoalId.has_value() ? goals.getGoal(*goal.parentGoalId) : nullptr;
					open(work, goal, field != nullptr ? *field : goal);
				});
			}

			/// A field's seed is open to gather while what is stored, is carried to storage, and lies known, less what other fields
			/// take of it, is short of what the field wants beyond the seed in its sowers' hands.
			void countSeed() {
				const WorkHandle			 work = kinds.forGoal(assets::WorkGoal::Seed);
				std::vector<const GoalTask*> wanting;
				goals.forEachGoalOfType(GoalType::Seed, [&](const GoalTask& goal) { wanting.push_back(&goal); });
				count.reads.goals += static_cast<uint32_t>(wanting.size());
				std::ranges::sort(wanting, {}, &GoalTask::id);
				std::map<uint32_t, uint32_t> inStock;
				for (const GoalTask* goal : wanting) {
					const GoalTask* field = goal->parentGoalId.has_value() ? goals.getGoal(*goal->parentGoalId) : nullptr;
					const uint32_t	item = goal->yieldDefNameId;
					if (field == nullptr || !work.valid()) {
						continue;
					}
					const auto [stock, isNew] = inStock.try_emplace(item, 0U);
					if (isNew) {
						for (const Lying& pile : loosePiles(item)) {
							stock->second += pile.units;
						}
						if (const auto held = stored.find(item); held != stored.end()) {
							for (const Stored& each : held->second) {
								stock->second += each.units;
							}
						}
						for (const auto& [toward, loads] : carried) {
							const GoalTask* root = toward.second == item ? goals.getGoal(toward.first) : nullptr;
							if (root != nullptr && root->owner == GoalOwner::StorageGoalSystem) {
								for (const Load& load : loads) {
									stock->second += load.units;
								}
							}
						}
					}
					const uint32_t wanted = goals.remainingNeed(world, field->id, item, NeedBasis::Stock);
					const uint32_t need = wanted - inHandFor(*field, item, wanted).units;
					const uint32_t covered = std::min(need, stock->second);
					stock->second -= covered;
					const uint32_t source = covered < need ? sourceOf(item) : 0U;
					if (source != 0) {
						openIn({
							.row = goalWorkRow(reading, {.work = work, .goal = *goal, .root = *field, .item = item, .source = source}),
							.goalId = goal->id,
							.rootGoalId = field->id,
							.item = item,
							.source = source,
						});
					}
				}
			}

			/// What `root`, a station's craft or a build site, is still short of.
			void supply(const GoalTask& root) {
				struct Ways {
					const GoalTask* haul = nullptr;
					const GoalTask* cut = nullptr;
				};
				const auto*				 queue = root.type == GoalType::Craft ? world.getComponent<WorkQueue>(root.destinationEntity) : nullptr;
				const CraftingJob*		 job = queue != nullptr ? queue->getNextJob() : nullptr;
				const assets::RecipeDef* recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
				std::map<uint32_t, Ways> wanted;
				for (const GoalTask* child : goals.getChildGoals(root.id)) {
					++count.reads.goals;
					// Held while the site is cleared: not asked for yet.
					if (!bringsGoods(*child) || child->status == GoalStatus::Blocked || child->acceptedDefNameIds.empty()) {
						continue;
					}
					// The wait for enough of one of several, which nothing is brought for yet.
					if (child->acceptedDefNameIds.size() > 1) {
						if (recipe != nullptr && recipe->choice() != nullptr) {
							count.missingGroup[root.id] = recipe->choice()->group;
						}
						continue;
					}
					Ways& ways = wanted[child->acceptedDefNameIds.front()];
					(child->type == GoalType::Haul ? ways.haul : ways.cut) = child;
				}
				// Of the materials a craft may still settle on, only one will be brought.
				bool choiceCounted = false;
				for (const auto& [item, ways] : wanted) {
					if (job != nullptr && std::ranges::find(job->openMaterials, item) != job->openMaterials.end() && std::exchange(choiceCounted, true)) {
						continue;
					}
					const uint32_t need = goals.remainingNeed(world, root.id, item, NeedBasis::Stock);
					Coming		   coming = inHandFor(root, item, need);
					takeStock(coming, root, item, need, std::nullopt);
					const bool	   lacking = coming.units < need;
					if (lacking) {
						count.missing[root.id].push_back(item);
					}
					openGoods(root, item, std::move(coming), ways.haul != nullptr ? *ways.haul : root, lacking ? ways.cut : nullptr);
				}
			}

			/// What the storage containers have room for. Stock is dealt in the order the sim fills them (destinationRank): what
			/// each is short of its minimum first, then what else they take, the highest level first.
			void stockContainers() {
				std::vector<Stocking> stockings;
				for (const GoalTask* root : rootsOf(GoalType::Haul)) {
					if (root->status != GoalStatus::NowhereToStand) {
						gatherStockings(*root, stockings);
					}
				}
				// Goods in hand and dealt, of one item or another, are there for every item of the category.
				const auto arriving = [&](const Stocking& each) {
					return Moving{.ofItem = each.coming.units, .ofCategory = comingOf[{each.root->id, categoryOf(each.item)}]};
				};
				struct Turn {
					Stocking* stocking = nullptr;
					uint8_t	  rank = 0;
					/// What it is short of alone; none for all there is room for.
					NeedBasis basis = NeedBasis::Stock;
				};
				std::vector<Turn> turns;
				for (Stocking& each : stockings) {
					const StoragePriority level = priorityOf(each.root->destinationEntity, each.item);
					const RootNeed&		  need = needOf(each);
					if (need.storage.has_value() && need.storage->shortage(arriving(each)) > 0) {
						turns.push_back({.stocking = &each, .rank = destinationRank(level, true), .basis = NeedBasis::Harvest});
					}
					turns.push_back({.stocking = &each, .rank = destinationRank(level, false)});
				}
				std::ranges::stable_sort(turns, std::ranges::greater{}, &Turn::rank);
				for (const Turn& turn : turns) {
					Stocking& stocking = *turn.stocking;
					// Past its minimum it is only stocked, with what lies near it.
					const std::optional<world::WorldPoint> nearOnly =
						turn.basis == NeedBasis::Stock ? positionOf(stocking.root->destinationEntity) : std::nullopt;
					if (!available(*stocking.root, stocking.item, turn.rank, nearOnly)) {
						continue;
					}
					const uint32_t before = stocking.coming.units;
					const uint32_t wanted = before + roomFor(stocking, turn.basis, arriving(stocking));
					takeStock(stocking.coming, *stocking.root, stocking.item, wanted, turn.rank, nearOnly);
					comingOf[{stocking.root->id, categoryOf(stocking.item)}] += stocking.coming.units - before;
				}
				// What an item is short of is cut for by itself. What its category is short of past those is one more task, which any
				// of the category's cuts would do for: one open already that somebody can do and that may bring that much, or else the
				// first somebody can do, the first somebody is allowed, or the first of all.
				const auto wantsCut = [&](Stocking& each) {
					return each.cut != nullptr && !each.opensCut && needOf(each).left(NeedBasis::Harvest, arriving(each)) > 0;
				};
				const auto ownShortage = [&](const Stocking& each) {
					return each.need->storage.has_value() ? each.need->storage->ownShortage(arriving(each)) : 0U;
				};
				std::map<InCategory, uint32_t> ownShort;
				std::vector<Stocking*>		   opened;
				for (Stocking& each : stockings) {
					if (wantsCut(each) && (ownShortage(each) > 0 || worked.contains(each.cut->id))) {
						each.opensCut = true;
						ownShort[{each.root->id, categoryOf(each.item)}] += ownShortage(each);
						opened.push_back(&each);
					}
				}
				std::set<InCategory> cutFor;
				for (const Stocking* each : opened) {
					const InCategory category{each->root->id, categoryOf(each->item)};
					const auto&		 level = each->need->storage;
					const uint32_t	 ofCategory = level.has_value() ? level->categoryShort(arriving(*each)) : 0U;
					const uint32_t	 rest = ofCategory - std::min(ofCategory, ownShort[category]);
					// Its own maximum can keep an item from bringing the rest.
					const auto bringsRest = [&] { return level->shortage(arriving(*each)) - ownShortage(*each) >= rest; };
					if (rest == 0 || (bringsRest() && (worked.contains(each->cut->id) || someoneMayCut(*each, true)))) {
						cutFor.insert(category);
					}
				}
				const auto openFirst = [&](const auto& isFit) {
					for (Stocking& each : stockings) {
						const InCategory category{each.root->id, categoryOf(each.item)};
						if (!cutFor.contains(category) && wantsCut(each) && isFit(each)) {
							each.opensCut = true;
							cutFor.insert(category);
						}
					}
				};
				openFirst([&](const Stocking& each) { return someoneMayCut(each, true); });
				openFirst([&](const Stocking& each) { return someoneMayCut(each, false); });
				openFirst([](const Stocking&) { return true; });
				for (Stocking& each : stockings) {
					openGoods(*each.root, each.item, std::move(each.coming), *each.root, each.opensCut ? each.cut : nullptr);
				}
			}

			/// Whether any colonist is allowed the row `stocking`'s cut falls under and, with `ableToo`, could do the cut: knows
			/// something of that kind to cut for it, and has or could get what it takes.
			[[nodiscard]] bool someoneMayCut(const Stocking& stocking, bool ableToo) {
				const WorkHandle work = kinds.forGoal(assets::WorkGoal::Harvest);
				if (!work.valid()) {
					return false;
				}
				const uint32_t	source = sourceOf(stocking.item);
				const RowHandle row = goalWorkRow(
					reading, {.work = work, .goal = *stocking.cut, .root = *stocking.root, .item = stocking.item, .source = source}
				);
				const auto [found, asked] = mayCut.try_emplace({row.index, stocking.item, ableToo}, false);
				if (asked) {
					world.visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
						found->second = !workPriorityOf(world, colonist, row).setting.forbidden && (!ableToo || couldCutLike(source, stocking.item, colonist));
						return !found->second;
					});
				}
				return found->second;
			}

			/// Whether `colonist` knows something that yields `item`, cut the way `source` is, that they could cut.
			[[nodiscard]] bool couldCutLike(uint32_t source, uint32_t item, EntityID colonist) {
				const auto* memory = world.getComponent<Memory>(colonist);
				if (source == 0 || memory == nullptr) {
					return false;
				}
				const auto kindOf = [&](uint32_t definition) -> const std::string& {
					return definitions.getDefinitionById(definition)->capabilities.harvestable->orderKind;
				};
				return std::ranges::any_of(memory->definitionsWith(assets::CapabilityType::Harvestable), [&](uint32_t known) {
					return definitions.harvestYieldId(known) == item && kindOf(known) == kindOf(source) && tools.couldCut(known, colonist, *memory);
				});
			}

			/// Things somebody owns that belong in a storage container, each toward the one it is being hauled to or the best
			/// that still takes it (OpenStorage), and those being carried there. What its owner is on the way to is theirs.
			void countOwnedHauls() {
				const auto openOne = [&](OpenWork piece) {
					const auto same = std::ranges::find_if(count.work, [&](const OpenWork& each) {
						return each.row == piece.row && each.rootGoalId == piece.rootGoalId && each.item == piece.item && each.source == 0;
					});
					if (same == count.work.end()) {
						openIn(std::move(piece));
						return;
					}
					same->stores.insert(same->stores.end(), piece.stores.begin(), piece.stores.end());
					same->ownedPlaces.insert(same->ownedPlaces.end(), piece.ownedPlaces.begin(), piece.ownedPlaces.end());
					same->otherRoots.insert(same->otherRoots.end(), piece.otherRoots.begin(), piece.otherRoots.end());
					same->inHand = same->inHand || piece.inHand;
				};
				for (auto [colonist, task, member] : world.view<Task, ColonyMember>()) {
					const ChainProgress& chain = task.chain;
					if (chain.active() && chain.carriesOff && chain.entryKind == ChainEntryKind::Work && chain.goal.uniqueItem != kInvalidEntity &&
						chain.row.valid()) {
						openOne({.row = chain.row, .goalId = chain.goal.goalId, .rootGoalId = chain.goal.rootGoalId, .item = chain.goal.item, .inHand = true});
					}
				}
				const auto* storage = world.tryGetSystem<StorageGoalSystem>();
				if (storage == nullptr) {
					return;
				}
				ColonyStorageKnowledge	  knowledge;
				StorageContainerRoomCache rooms;
				OpenStorage				  open(world, definitions, rooms, claims);
				for (const OwnedHaul& haul : storage->ownedHauls()) {
					const std::optional<ClaimHolder> claimant = claimedById.holderOf(haul.item);
					if (!isStillToHaul(world, haul) || (claimant.has_value() && !isMovingThing(world, claimant->colonist, haul.item))) {
						continue;
					}
					const uint32_t	item = definitions.getDefNameId(world.getComponent<UniqueItem>(haul.item)->defName);
					const bool		loose = haul.from.place == ItemPlace::Pile;
					// Whoever is on the way to it has picked where it goes, and that one place is his.
					std::vector<OpenStorage::Way> ways;
					const GoalTask*				  root = nullptr;
					if (claimant.has_value()) {
						root = goals.getGoal(world.getComponent<Task>(claimant->colonist)->chain.goal.rootGoalId);
					} else {
						ways = open.waysFor(haul.item, loose ? kInvalidEntity : haul.from.holder, haul.choices);
						std::erase_if(ways, [](const OpenStorage::Way& way) { return !isInHaulingReach(way.choice.meters, way.choice.isShort); });
						root = !ways.empty() ? ways.front().root : nullptr;
					}
					const WorkHandle work = kinds.haulFrom(loose ? assets::CandidateSource::Pile : assets::CandidateSource::StorageContainer);
					if (root == nullptr || root->owner != GoalOwner::StorageGoalSystem || !work.valid() ||
						!isKnownAt(world, definitions, knowledge, haul.from, item)) {
						continue;
					}
					const world::WorldPoint at = world.getComponent<Location>(haul.from.holder)->point;
					OpenWork piece{
						.row = goalWorkRow(reading, {.work = work, .goal = *root, .root = *root, .item = item}),
						.goalId = root->id,
						.rootGoalId = root->id,
						.item = item,
					};
					(loose ? piece.ownedPlaces : piece.stores).push_back(loose ? placeKey(at, item) : verdictKeyOf(EntityKey{haul.from.holder}, at));
					for (std::size_t other = 1; other < ways.size(); ++other) {
						piece.otherRoots.push_back(ways[other].root->id);
					}
					openOne(std::move(piece));
				}
			}

			/// Each item there is any of, or any to cut, that the storage container of `root` takes, with what is in hand for it.
			void gatherStockings(const GoalTask& root, std::vector<Stocking>& stockings) {
				// Those its rules name come first, in their order, and the rest by name.
				std::vector<uint32_t> items = root.acceptedDefNameIds;
				const auto			  unnamed = std::ranges::stable_partition(items, [&](uint32_t item) {
					   return isNamedByRule(world, definitions, root.destinationEntity, item);
				});
				const auto			  named = std::ranges::distance(items.begin(), unnamed.begin());
				for (const uint32_t item : looseItems()) {
					const assets::AssetDefinition* definition = definitions.getDefinitionById(item);
					if (definition != nullptr && std::ranges::find(root.acceptedCategories, definition->category) != root.acceptedCategories.end()) {
						items.push_back(item);
					}
				}
				std::unordered_map<uint32_t, const GoalTask*> cuts;
				for (const GoalTask* child : goals.getChildGoals(root.id)) {
					++count.reads.goals;
					if (child->type == GoalType::Harvest) {
						cuts.emplace(child->yieldDefNameId, child);
						items.push_back(child->yieldDefNameId);
					}
				}
				// Taken up by its category, the last pile of an item is no longer lying loose.
				for (auto held = carried.lower_bound({root.id, 0U}); held != carried.end() && held->first.first == root.id; ++held) {
					items.push_back(held->first.second);
				}
				// Ids follow the order the assets were loaded in, which isn't the same on every machine.
				std::sort(items.begin() + named, items.end(), [this](uint32_t first, uint32_t second) {
					return definitions.getDefName(first) < definitions.getDefName(second);
				});
				std::unordered_set<uint32_t> asked;
				for (const uint32_t item : items) {
					if (!asked.insert(item).second) {
						continue;
					}
					const auto cut = cuts.find(item);
					const bool inHand = carried.contains({root.id, item});
					if (cut == cuts.end() && !inHand && !anyLying(item) && !stored.contains(item)) {
						continue;
					}
					Stocking& stocking = stockings.emplace_back(Stocking{.root = &root, .item = item, .cut = cut != cuts.end() ? cut->second : nullptr});
					if (inHand) {
						uint32_t& ofCategory = comingOf[{root.id, categoryOf(item)}];
						stocking.coming = inHandFor(root, item, roomFor(stocking, NeedBasis::Stock, {.ofCategory = ofCategory}));
						ofCategory += stocking.coming.units;
					}
				}
			}

			[[nodiscard]] const RootNeed& needOf(Stocking& stocking) {
				if (!stocking.need.has_value()) {
					stocking.need = goals.rootNeed(world, stocking.root->id, stocking.item, &totalsOf[stocking.root->destinationEntity]);
				}
				return *stocking.need;
			}

			/// How many more it takes once `arriving` is there.
			[[nodiscard]] uint32_t roomFor(Stocking& stocking, NeedBasis basis, Moving arriving) {
				if (!std::exchange(stocking.roomAsked, true)) {
					++count.reads.roomChecks;
				}
				return needOf(stocking).left(basis, arriving);
			}

			[[nodiscard]] assets::ItemCategory categoryOf(uint32_t item) const {
				const auto* definition = definitions.getDefinitionById(item);
				return definition != nullptr ? definition->category : assets::ItemCategory::None;
			}

			/// Goods on their way in a colonist's arms or pack, by the root they are for. Those of one asleep or
			/// searching for food or water are not coming, as the claims read them.
			void gatherCarried() {
				const auto note = [&](const auto& claims, RowHandle row) {
					for (const Claim& claim : claims) {
						if (claim.kind() != ClaimKind::InFlight) {
							continue;
						}
						const uint32_t units = cargoOnClaims(claims, claim.target().goalId(), claim.itemDefNameId());
						if (units > 0) {
							carried[{claim.target().goalId(), claim.itemDefNameId()}].push_back({.row = row, .units = units});
						}
					}
				};
				for (auto [colonist, task, member] : world.view<Task, ColonyMember>()) {
					if (task.chain.active()) {
						worked.insert(task.chain.goal.goalId);
					}
					note(task.claims, task.chain.row);
					for (const SuspendedWork& record : task.load) {
						if (task.holdsGoodsOf(record)) {
							note(record.claims, record.row);
						}
					}
				}
			}

			/// What colonists have set out for and not yet lifted, by the root it is for. One whose way there failed holds none
			/// of it, as the claims read him.
			void gatherPromised() {
				for (auto [colonist, task] : world.view<Task>()) {
					if (task.navState == NavState::CantFindWayTo) {
						continue;
					}
					for (const Claim& toward : task.claims) {
						if (toward.kind() != ClaimKind::InFlight) {
							continue;
						}
						for (const Claim& share : task.claims) {
							if (share.kind() == ClaimKind::SourceQuantity && share.itemDefNameId() == toward.itemDefNameId()) {
								promised[{toward.target().goalId(), share.itemDefNameId()}].push_back(share);
							}
						}
					}
				}
			}

			/// Take out of the stock the `item` colonists have set out for to bring to `root`.
			void takePromised(const GoalTask& root, uint32_t item) {
				const auto shares = promised.find({root.id, item});
				if (shares == promised.end()) {
					return;
				}
				for (const Claim& share : shares->second) {
					if (const PlaceKey* place = share.target().place(); place != nullptr) {
						std::vector<Lying>& lying = loosePiles(item);
						if (const auto pile = std::ranges::find(lying, *place, &Lying::key); pile != lying.end()) {
							pile->units -= std::min(pile->units, share.quantity());
						}
					} else if (const auto held = stored.find(item); held != stored.end()) {
						const auto from = std::ranges::find(held->second, share.target().entityId(), &Stored::storageContainer);
						if (from != held->second.end()) {
							dealFrom(*from, item, std::min(from->units, share.quantity()));
						}
					}
				}
			}

			void dealFrom(Stored& from, uint32_t item, uint32_t units) {
				from.units -= units;
				from.dealt += units;
				dealtOf[{from.storageContainer, categoryOf(item)}] += units;
			}

			/// What of `item` is in hand for `root`, up to `wanted` units.
			[[nodiscard]] Coming inHandFor(const GoalTask& root, uint32_t item, uint32_t wanted) const {
				Coming coming;
				if (const auto loads = carried.find({root.id, item}); loads != carried.end()) {
					for (const Load& load : loads->second) {
						if (coming.units == wanted) {
							break;
						}
						coming.units += std::min(load.units, wanted - coming.units);
						const RowHandle row = rowOf(load, root, item);
						if (row.valid() && std::ranges::find(coming.inHand, row) == coming.inHand.end()) {
							coming.inHand.push_back(row);
						}
					}
				}
				return coming;
			}

			/// Speak for stock of `item` for `root` until `wanted` units are coming: loose ones, then stored ones. `rank` is a
			/// storage container's (destinationRank), none for any other destination. `nearOnly` leaves out what hauling that only
			/// stocks a container there doesn't go for.
			void takeStock(
				Coming&									coming,
				const GoalTask&							root,
				uint32_t								item,
				uint32_t								wanted,
				std::optional<uint8_t>					rank,
				const std::optional<world::WorldPoint>& nearOnly = std::nullopt
			) {
				if (coming.units >= wanted) {
					return;
				}
				uint32_t picked = 0;
				for (Lying& pile : loosePiles(item)) {
					const uint32_t units = std::min(wanted - coming.units, pile.units);
					if (units > 0 && isHauledTo(nearOnly, pile)) {
						pile.units -= units;
						picked += units;
						coming.units += units;
					}
				}
				coming.taken += picked;
				if (const auto held = stored.find(item); held != stored.end()) {
					for (Stored& each : held->second) {
						const uint32_t units = std::min(wanted - coming.units, unitsToPull(each, root, item, rank));
						if (units > 0 && isHauledTo(nearOnly, each)) {
							dealFrom(each, item, units);
							coming.taken += units;
							coming.units += units;
							if (std::ranges::find(coming.stores, each.key) == coming.stores.end()) {
								coming.stores.push_back(each.key);
							}
						}
					}
				}
				if (picked > 0 || !coming.haul.valid()) {
					coming.haul = kinds.haulFrom(picked > 0 ? assets::CandidateSource::Pile : assets::CandidateSource::StorageContainer);
				}
			}

			/// The row a load is brought in under. An order's chain has none, and one from before a config was replaced may not be
			/// in it: that load is carried in.
			[[nodiscard]] RowHandle rowOf(const Load& load, const GoalTask& root, uint32_t item) const {
				if (load.row.valid() && load.row.index < library.workRows.size()) {
					return load.row;
				}
				const WorkHandle work = kinds.carriedIn();
				return work.valid() ? goalWorkRow(reading, {.work = work, .goal = root, .root = root, .item = item}) : RowHandle{};
			}

			void gatherStored() {
				count.reads.storageContainers = static_cast<uint32_t>(world.count<StorageConfiguration>());
				for (const queries::KnownStorageContainer& known : collectReachableStores(world, definitions)) {
					if (!definitions.hasCapability(known.item, assets::CapabilityType::Carryable)) {
						continue;
					}
					const auto&	   store = *world.getComponent<Inventory>(known.storageContainer);
					const uint32_t units = sharedQuantity(world, store, definitions.getDefName(known.item), claimedById);
					if (units > 0) {
						stored[known.item].push_back(
							{.storageContainer = known.storageContainer, .key = known.key, .priority = known.priority, .units = units}
						);
					}
				}
			}

			/// The items some member remembers lying loose, by id.
			[[nodiscard]] const std::vector<uint32_t>& looseItems() {
				if (!looseKnown.has_value()) {
					const std::unordered_set<uint32_t> remembered = collectLooseSources(world);
					looseKnown.emplace(remembered.begin(), remembered.end());
					std::ranges::sort(*looseKnown);
				}
				return *looseKnown;
			}

			[[nodiscard]] std::optional<world::WorldPoint> positionOf(EntityID entity) const {
				const auto* at = world.getComponent<Location>(entity);
				return at != nullptr ? std::optional(at->point) : std::nullopt;
			}

			/// Whether hauling that only stocks a container at `nearOnly` fetches from `from`; any work does where it is none.
			[[nodiscard]] static bool isHauledTo(const std::optional<world::WorldPoint>& nearOnly, world::WorldPoint from) {
				return !nearOnly.has_value() || isInHaulingReach(metersApart(*nearOnly, from), false);
			}
			[[nodiscard]] static bool isHauledTo(const std::optional<world::WorldPoint>& nearOnly, const Lying& from) {
				return from.isAwaited || isHauledTo(nearOnly, from.at);
			}
			[[nodiscard]] bool isHauledTo(const std::optional<world::WorldPoint>& nearOnly, const Stored& from) const {
				const std::optional<world::WorldPoint> at = positionOf(from.storageContainer);
				return !at.has_value() || isHauledTo(nearOnly, *at);
			}

			[[nodiscard]] bool anyLying(uint32_t item) {
				return std::ranges::any_of(loosePiles(item), [](const Lying& pile) { return pile.units > 0; });
			}

			/// Shared units of `item` lying in the piles the colony remembers, less what is already spoken for and what somebody
			/// is on their way for by its id. A pile gone since it was seen is one unit, as the colony still believes in it and
			/// somebody will go to look, but none once a member knows it is gone.
			[[nodiscard]] std::vector<Lying>& loosePiles(uint32_t item) {
				const auto [found, asked] = loose.try_emplace(item);
				if (asked && std::ranges::binary_search(looseItems(), item)) {
					auto*						 actions = world.tryGetSystem<ActionSystem>();
					if (!knownGone.has_value()) {
						knownGone = collectKnownGone(world);
					}
					std::unordered_set<PlaceKey> read;
					for (auto [colonist, memory, member] : colonyMemories(world)) {
						for (const PlaceKey key : memory.worldEntitiesOfDef(item)) {
							if (!read.insert(key).second) {
								continue;
							}
							++count.reads.piles;
							const world::WorldPoint at = memory.getWorldEntity(key)->position;
							if (actions == nullptr || actions->loosePiles().any(world, item, at) == kInvalidEntity) {
								if (!knownGone->contains(key)) {
									found->second.push_back({.key = key, .at = at, .units = 1U});
								}
							} else if (const EntityID pile = actions->loosePiles().find(world, item, at, kInvalidEntity, claimedById); pile != kInvalidEntity) {
								const auto& stack = *world.getComponent<ResourceStack>(pile);
								found->second.push_back({.key = key, .at = at, .units = stack.quantity, .isAwaited = isAwaitedInStorage(world, stack, item)});
							}
						}
					}
				}
				return found->second;
			}

			/// Whether any of `item` that work for `root` would take is left, lying loose or in a storage container.
			[[nodiscard]] bool available(
				const GoalTask& root, uint32_t item, std::optional<uint8_t> rank, const std::optional<world::WorldPoint>& nearOnly
			) {
				const auto held = stored.find(item);
				return std::ranges::any_of(loosePiles(item), [&](const Lying& pile) { return pile.units > 0 && isHauledTo(nearOnly, pile); }) ||
					   (held != stored.end() && std::ranges::any_of(held->second, [&](const Stored& each) {
							return unitsToPull(each, root, item, rank) > 0 && isHauledTo(nearOnly, each);
						}));
			}

			/// How many of the units left in `from` work for `root` may take: the sim's rule on which storage container is pulled
			/// from (work/pulling.xml), said here and nowhere else in the count. A craft and a build take from any, down to
			/// nothing; a storage container only an item its goal names, from one it may pull it out of (mayPull), which keeps its
			/// own minimums, the item's and its category's. So one that is short, holding nothing past them, never takes from
			/// itself.
			[[nodiscard]] uint32_t unitsToPull(const Stored& from, const GoalTask& root, uint32_t item, std::optional<uint8_t> rank) {
				if (rank.has_value()) {
					const bool named = std::ranges::find(root.acceptedDefNameIds, item) != root.acceptedDefNameIds.end();
					if (!named || !mayPull(world, definitions, from.storageContainer, from.priority, root.destinationEntity, *rank, item)) {
						return 0;
					}
				}
				if (!leavesMinimum(world, root.id) || ownerOf(world, from.storageContainer) != kInvalidEntity) {
					return from.units;
				}
				// What the count has dealt already is gone from it, and so is what somebody is on the way to by its id.
				const StorageLevel level = storageLevelOf(world, definitions, from.storageContainer, item, &totalsOf[from.storageContainer]);
				Moving			   leaving = claimedByIdIn(world, definitions, level, from.storageContainer, item, claimedById);
				leaving.ofItem += from.dealt;
				if (const auto dealt = dealtOf.find({from.storageContainer, level.category}); dealt != dealtOf.end()) {
					leaving.ofCategory += dealt->second;
				}
				return std::min(from.units, level.spare(leaving));
			}

			[[nodiscard]] StoragePriority priorityOf(EntityID container, uint32_t item) const {
				const auto* config = world.getComponent<StorageConfiguration>(container);
				const auto* definition = definitions.getDefinitionById(item);
				return config != nullptr && definition != nullptr ? config->getPriorityFor(definition->defName, definition->category)
																  : StoragePriority::Low;
			}

			/// What a cut for `item` would be of, which its row goes by: a harvestable some member could cut, or failing that one a
			/// member knows of; the lowest id of either.
			[[nodiscard]] uint32_t sourceOf(uint32_t item) {
				const auto [found, asked] = sources.try_emplace(item, 0U);
				if (asked) {
					bool cuttable = false;
					for (auto [colonist, memory, member] : colonyMemories(world)) {
						for (const uint32_t source : memory.definitionsWith(assets::CapabilityType::Harvestable)) {
							if (definitions.harvestYieldId(source) != item) {
								continue;
							}
							const bool his = tools.couldCut(source, colonist, memory);
							if (found->second == 0 || (his && !cuttable) || (his == cuttable && source < found->second)) {
								found->second = source;
							}
							cuttable = cuttable || his;
						}
					}
				}
				return found->second;
			}

			World&						 world;
			const assets::EntryLibrary&	 library;
			const assets::AssetRegistry& definitions = assets::AssetRegistry::Get();
			const GoalTaskRegistry&		 goals = GoalTaskRegistry::Get();
			ObtainableTools				 tools{world, definitions};
			WorkKinds					 kinds;
			GoalWorkReading				 reading;
			OpenWorkCount				 count;
			ClaimIndex					 claims;
			const ItemsClaimed			 claimedById{.index = &claims, .self = {}};

			std::map<std::pair<uint64_t, uint32_t>, std::vector<Load>>	carried;
			std::map<std::pair<uint64_t, uint32_t>, std::vector<Claim>> promised;
			std::unordered_map<uint32_t, std::vector<Stored>>			stored;
			std::map<InCategory, uint32_t>								dealtOf;  // out of each storage container
			std::map<InCategory, uint32_t>								comingOf; // to each root, in hand or dealt
			std::unordered_map<EntityID, std::optional<CategoryTotals>>	totalsOf; // by storage container
			std::unordered_set<uint64_t>								worked;	  // the goals colonists are on
			std::unordered_map<uint32_t, std::vector<Lying>>				loose;
			std::optional<std::vector<uint32_t>>						looseKnown;
			std::optional<std::unordered_set<PlaceKey>>				knownGone;
			std::unordered_map<uint32_t, uint32_t>						sources;
			std::map<std::tuple<std::size_t, uint32_t, bool>, bool>		mayCut; // by row, item, and whether they must be able to
		};

		/// The definition work on `goal` cuts, whose tool it takes: the marked thing's, or `source`; 0 for work that cuts
		/// nothing.
		[[nodiscard]] uint32_t cutOf(const OpenWork& work, const GoalTask& goal) {
			return goal.marked.has_value() ? goal.destinationDefNameId : work.source;
		}

	} // namespace

	bool standsIdle(const World& world, EntityID colonist) {
		const auto* task = world.getComponent<Task>(colonist);
		return task == nullptr || (!task->isActive() && task->reason.empty());
	}

	bool foundNoWork(const World& world, EntityID colonist) {
		if (world.hasComponent<PlayerControlled>(colonist)) {
			return false;
		}
		const auto* task = world.getComponent<Task>(colonist);
		return standsIdle(world, colonist) || (task->isActive() && task->chain.entryKind == ChainEntryKind::Idle);
	}

	bool isIdle(const World& world, const assets::EntryLibrary& library, EntityID colonist) {
		if (!foundNoWork(world, colonist)) {
			return false;
		}
		// An idle row of a behavior that has a need is for that need: food gathered for the next meal.
		const auto* task = world.getComponent<Task>(colonist);
		const bool	forANeed = task != nullptr && task->isActive() && std::ranges::any_of(library.behaviors, [&](const assets::BehaviorEntry& behavior) {
			 return !behavior.needs.empty() && std::ranges::any_of(behavior.idle, [&](const assets::IdleRow& row) {
				 return row.chain.handle == task->chain.frames[0].chain;
			 });
		});
		if (forANeed) {
			return false;
		}
		// Needs rank over idling, so one he looked to meet and couldn't is in the trace, and not taken.
		const auto* trace = world.getComponent<DecisionTrace>(colonist);
		return trace == nullptr || std::ranges::none_of(trace->options, [](const EvaluatedOption& option) {
				   return option.needSlot != kNoNeedSlot && option.status != OptionStatus::Satisfied;
			   });
	}

	OpenWorkCount countOpenWork(World& world, const assets::EntryLibrary& library) {
		return OpenWorkCounter(world, library).take();
	}

	RefillWaits refillWaits(World& world, const assets::EntryLibrary& library, const ClaimIndex& claims) {
		RefillWaits							   waits;
		OpenWorkCounter						   counter(world, library);
		const auto							   shortages = counter.takeRefills(claims);
		const OpenWorkCount&				   count = counter.counted();
		WorkStalls							   stalls(world, library, count);
		const auto							   someoneIdle = [&](assets::EntryHandle<assets::WorkRow> row) {
			bool idle = false;
			world.visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
				idle = !workPriorityOf(world, colonist, row).setting.forbidden && isIdle(world, library, colonist);
				return !idle;
			});
			return idle;
		};
		for (const OpenWorkCounter::Shortage& each : shortages) {
			std::vector<std::size_t> hauls; // of a category, one for each of its items there is any of
			for (const auto& [index, units] : each.pieces) {
				const OpenWork& work = count.work[index];
				if (work.goalId == each.root->id) {
					hauls.push_back(index);
					continue;
				}
				// One cut makes up what its item is short of and what the category is, and is asked for the more of the two.
				std::vector<RefillWait>& ofCut = waits[work.goalId];
				if (!ofCut.empty()) {
					ofCut.front().units = std::max(ofCut.front().units, units);
					continue;
				}
				ofCut.push_back({
					.item = work.item,
					.category = each.category,
					.units = units,
					.ways = each.category != assets::ItemCategory::None ? each.ways : std::vector{std::pair{work.goalId, work.item}},
					.reason = stalls.ofPiece(index),
					.someoneIdle = someoneIdle(work.row),
				});
			}
			if (hauls.empty()) {
				continue;
			}
			const std::size_t nearest =
				*std::ranges::max_element(hauls, {}, [&](std::size_t index) { return nearnessOf(stalls.ofPiece(index).stall); });
			waits[each.root->id].push_back({
				.item = count.work[nearest].item,
				.category = each.category,
				.units = each.units,
				.ways = each.ways,
				.reason = stalls.ofPiece(nearest),
				.someoneIdle = std::ranges::any_of(hauls, [&](std::size_t index) { return someoneIdle(count.work[index].row); }),
			});
		}
		for (const OpenWorkCounter::Shortage& each : shortages) {
			if (!each.pieces.empty()) {
				continue;
			}
			RefillWait& wait =
				waits[each.root->id].emplace_back(RefillWait{.item = each.item, .category = each.category, .units = each.units, .ways = each.ways});
			if (each.stall != WorkStall::None) {
				wait.reason = WorkStallReason{.stall = each.stall};
			}
		}
		return waits;
	}

	std::vector<bool> rowsTakingWork(const assets::EntryLibrary& library) {
		std::vector<bool> taking(library.workRows.size(), false);
		const auto		  take = [&](RowHandle row) {
			   if (row.valid()) {
				   taking[row.index] = true;
			   }
		};
		const auto rootsOf = [](assets::WorkGoal goal) -> std::vector<std::optional<assets::WorkRoot>> {
			using enum assets::WorkRoot;
			switch (goal) {
				case assets::WorkGoal::Haul:
				case assets::WorkGoal::Harvest:
				case assets::WorkGoal::Root: return {Build, Craft, Storage};
				case assets::WorkGoal::Craft: return {Craft};
				case assets::WorkGoal::Build: return {Build};
				case assets::WorkGoal::Marked: return {std::nullopt, Build, Field};
				case assets::WorkGoal::Till:
				case assets::WorkGoal::Seed:
				case assets::WorkGoal::Sow:
				case assets::WorkGoal::Reap:
					return {Field};
				case assets::WorkGoal::Deconstruct:
				case assets::WorkGoal::PlacePackaged:
				case assets::WorkGoal::Care: break;
			}
			return {std::nullopt};
		};
		for (uint32_t index = 0; index < library.work.size(); ++index) {
			const assets::WorkEntry& work = library.work[index];
			// There is always another recipe, station, item, or skill than those the matches name, so a row that names one takes
			// some, and what no match names is asked about with them left empty, as every root, kind of cut, and category.
			for (const assets::WorkRowMatch& match : work.rowMatches) {
				if (!match.recipe.empty() || match.station.has_value() || match.item.has_value() || !match.skill.empty()) {
					take(match.row);
				}
			}
			std::vector<assets::EntryHandle<assets::MarkEntry>> cuts;
			if (work.goal == assets::WorkGoal::Marked && work.mark.has_value()) {
				cuts.push_back(work.mark->handle);
			} else if (work.goal == assets::WorkGoal::Harvest || work.goal == assets::WorkGoal::Seed) {
				for (uint32_t mark = 0; mark < library.marks.size(); ++mark) {
					if (library.marks[mark].on == assets::CapabilityType::Harvestable) {
						cuts.push_back({mark});
					}
				}
			} else {
				cuts.emplace_back();
			}
			for (const std::optional<assets::WorkRoot> root : rootsOf(work.goal)) {
				for (const auto cut : cuts) {
					for (uint8_t category = 0; category < static_cast<uint8_t>(assets::ItemCategory::Count); ++category) {
						assets::WorkTask task{.work = {index}, .root = root, .cut = cut};
						if (category != static_cast<uint8_t>(assets::ItemCategory::None)) {
							task.itemCategory = static_cast<assets::ItemCategory>(category);
						}
						take(assets::workRowOf(library, task));
					}
				}
			}
		}
		for (const assets::NeedEntry& need : library.needs) {
			for (const assets::SatisfiedBy& way : need.satisfiedBy) {
				if (way.chain.has_value()) {
					take(assets::needRowOf(library, need.id, way.chain->handle));
				}
			}
		}
		return taking;
	}

	WorkStalls::WorkStalls(World& judgedWorld, const assets::EntryLibrary& entryLibrary, const OpenWorkCount& openWork)
		: world(judgedWorld),
		  tools(judgedWorld, assets::AssetRegistry::Get()),
		  library(entryLibrary),
		  count(openWork),
		  judged(openWork.work.size()) {}

	template <typename Judge>
	WorkStallReason WorkStalls::firstOf(RowHandle row, Judge&& judge) const {
		FirstStall			   first;
		const assets::WorkRow& branch = library.workRows[row.index];
		for (std::size_t index = 0; index < count.work.size(); ++index) {
			const uint32_t under = count.work[index].row.index;
			if (under < row.index || under >= branch.branchEnd) {
				continue;
			}
			if (!first.add(judge(index))) {
				break;
			}
		}
		return first.take();
	}

	WorkStallReason WorkStalls::of(RowHandle row) {
		return firstOf(row, [this](std::size_t index) { return ofPiece(index); });
	}

	WorkStallReason WorkStalls::of(RowHandle row, EntityID colonist) {
		return firstOf(row, [&](std::size_t index) { return reasonFor(index, colonist); });
	}

	const WorkStallReason& WorkStalls::ofPiece(std::size_t index) {
		if (!judged[index].has_value()) {
			judged[index] = reasonFor(count.work[index], allowedOn(count.work[index].row));
		}
		return *judged[index];
	}

	std::vector<std::string> WorkStalls::onlyToolsMissingFor(EntityID colonist) {
		std::set<std::string> lacked;
		for (std::size_t index = 0; index < count.work.size(); ++index) {
			const WorkStallReason piece = reasonFor(index, colonist);
			if (piece.stall == WorkStall::NobodyAllowed) {
				continue;
			}
			if (piece.stall != WorkStall::Missing) {
				return {};
			}
			for (const MissingForWork& each : piece.missing) {
				if (each.tool.empty()) {
					return {};
				}
				lacked.insert(each.tool);
			}
		}
		return {lacked.begin(), lacked.end()};
	}

	WorkStallReason WorkStalls::reasonFor(std::size_t index, EntityID colonist) {
		const std::vector<Colonist*>& allowedHere = allowedOn(count.work[index].row);
		const auto					  him = colonists.find(colonist);
		const bool may = him != colonists.end() && std::ranges::find(allowedHere, &him->second) != allowedHere.end();
		return reasonFor(count.work[index], may ? std::vector{&him->second} : std::vector<Colonist*>{});
	}

	const std::vector<WorkStalls::Colonist*>& WorkStalls::allowedOn(RowHandle row) {
		const auto				found = allowed.try_emplace(row.index);
		std::vector<Colonist*>& allowedHere = found.first->second;
		if (found.second) {
			world.visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
				if (workPriorityOf(world, colonist, row).setting.forbidden) {
					return true;
				}
				const auto [known, first] = colonists.try_emplace(colonist);
				Colonist& who = known->second;
				if (first) {
					who.entity = colonist;
					who.memory = world.getComponent<Memory>(colonist);
					who.reach = world.getComponent<SourceReachMemo>(colonist);
					who.foundNoWork = foundNoWork(world, colonist);
					who.yetToLook = who.foundNoWork;
					if (const auto* trace = world.getComponent<DecisionTrace>(colonist)) {
						who.yetToLook = who.foundNoWork && trace->rowsOff != forbiddenWorkRows(world, colonist);
						for (const EvaluatedOption& option : trace->options) {
							++readCount.options;
							if (option.chainGoalId != 0) {
								who.options[option.chainGoalId].push_back(&option);
							}
						}
					}
				}
				allowedHere.push_back(&who);
				return true;
			});
		}
		return allowedHere;
	}

	WorkStallReason WorkStalls::reasonFor(const OpenWork& work, const std::vector<Colonist*>& who) {
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(work.goalId);
		if (who.empty()) {
			return {.stall = WorkStall::NobodyAllowed};
		}
		// Whoever holds it brings it in once he is done with what took him away.
		if (work.inHand) {
			return {.stall = WorkStall::EveryoneBusy};
		}
		if (goal->status == GoalStatus::NowhereToStand) {
			return {.stall = WorkStall::Unreachable};
		}
		const auto lacks = count.missing.find(goal->id);
		const auto lacksOneOf = count.missingGroup.find(goal->id);
		if (work.item == 0 && (lacks != count.missing.end() || lacksOneOf != count.missingGroup.end())) {
			WorkStallReason reason{.stall = WorkStall::Missing};
			if (lacks != count.missing.end()) {
				for (const uint32_t item : lacks->second) {
					reason.missing.push_back({.item = item});
				}
			}
			if (lacksOneOf != count.missingGroup.end()) {
				reason.missing.push_back({.group = lacksOneOf->second});
			}
			return reason;
		}
		Sighting nearest;
		for (Colonist* colonist : who) {
			// One who could settles it, but for somebody out of work who has yet to look.
			if (nearest.standing == Standing::Able && !colonist->yetToLook) {
				continue;
			}
			Sighting sighting = sightingOf(*colonist, work, *goal);
			// Of two who would need different tools, the same one is named every time.
			if (sighting.standing > nearest.standing || (sighting.standing == nearest.standing && sighting.tool < nearest.tool)) {
				nearest = std::move(sighting);
			}
		}
		if (nearest.standing == Standing::Unseen) {
			const uint32_t cut = cutOf(work, *goal);
			if (std::ranges::none_of(who, [&](Colonist* colonist) { return toolFor(*colonist, cut) != HasTool::No; })) {
				nearest = {.standing = Standing::NoTool, .tool = toolToCut(assets::AssetRegistry::Get().getDefinitionById(cut))};
			}
		}
		if (nearest.standing == Standing::NoTool) {
			return {.stall = WorkStall::Missing, .missing = {{.tool = nearest.tool}}};
		}
		if (goal->status == GoalStatus::Blocked && work.item == 0) {
			return {.stall = WorkStall::NotReady};
		}
		switch (nearest.standing) {
			case Standing::Unseen: return {.stall = WorkStall::Unseen};
			case Standing::NoTool:
			case Standing::NoWay: return {.stall = WorkStall::Unreachable};
			case Standing::NotReady: return {.stall = WorkStall::NotReady};
			case Standing::NoRoom: return {.stall = WorkStall::NoRoom};
			case Standing::YetToLook: return {.stall = WorkStall::YetToLook};
			case Standing::Able: break;
		}
		return {.stall = WorkStall::EveryoneBusy};
	}

	WorkStalls::HasTool WorkStalls::toolFor(Colonist& who, uint32_t definition) {
		const auto [found, added] = who.tools.try_emplace(definition, HasTool::No);
		if (added) {
			++readCount.tools;
			const auto& toolType = toolToCut(assets::AssetRegistry::Get().getDefinitionById(definition));
			switch (tools.accessOf(toolType, who.entity, who.memory)) {
				case ToolAccess::None: break;
				case ToolAccess::OthersGet: found->second = HasTool::OthersGet; break;
				case ToolAccess::CouldGet:
					found->second = tools.hasRoomForOne(toolType, who.entity, *who.memory) ? HasTool::Yes : HasTool::NoRoom;
					break;
				case ToolAccess::Own: found->second = HasTool::Yes; break;
			}
		}
		return found->second;
	}

	WorkStalls::Sighting WorkStalls::sightingOf(Colonist& who, const OpenWork& work, const GoalTask& goal) {
		const auto& definitions = assets::AssetRegistry::Get();
		const auto	hasWay = [&, navigation = world.tryGetSystem<NavigationSystem>()](const PlaceKey& key) {
			return who.reach == nullptr || !knowsNoWayTo(*who.reach, navigation, key);
		};
		const auto	hasWayToPlaced = [&, navigation = world.tryGetSystem<NavigationSystem>()](EntityID placed, world::WorldPoint at) {
			return who.reach == nullptr || !knowsNoWayTo(world, *who.reach, navigation, EntityKey{placed}, at);
		};
		const auto	toolNamed = [&](uint32_t definition) { return toolToCut(definitions.getDefinitionById(definition)); };
		++readCount.sightings;
		bool		way = false;
		HasTool		tool = HasTool::Yes;
		std::string taking;
		if (goal.marked.has_value()) {
			const auto* creature = std::get_if<AnimalKey>(&goal.marked->key);
			const auto* thing = std::get_if<PlaceKey>(&goal.marked->key);
			const bool	crate = goal.destinationEntity != kInvalidEntity;
			const bool	seen = who.memory != nullptr && (creature != nullptr ? who.memory->knowsDynamicEntity(*creature)
														 : crate			 ? who.memory->knowsCrate(goal.destinationEntity, *thing)
																			 : who.memory->getWorldEntity(*thing) != nullptr);
			if (!seen) {
				return {};
			}
			tool = toolFor(who, goal.destinationDefNameId);
			if (tool == HasTool::No) {
				return {.standing = Standing::NoTool, .tool = toolNamed(goal.destinationDefNameId)};
			}
			taking = toolNamed(goal.destinationDefNameId);
			const auto* lying = crate ? world.getComponent<Location>(goal.destinationEntity) : nullptr;
			way = lying != nullptr && creature == nullptr
					  ? hasWayToPlaced(goal.destinationEntity, lying->point)
					  : hasWay(creature != nullptr ? creatureVerdictKey(world.liveAnimals().find(*creature)) : *thing);
		} else {
			// Its row is by the kind of cut, so only a source of that kind is one.
			if (work.source != 0) {
				const auto kindOf = [&](uint32_t definition) -> const std::string& {
					return definitions.getDefinitionById(definition)->capabilities.harvestable->orderKind;
				};
				bool					   cuttable = false;
				std::optional<std::string> lacks;
				if (who.memory != nullptr) {
					for (const uint32_t source : who.memory->definitionsWith(assets::CapabilityType::Harvestable)) {
						if (definitions.harvestYieldId(source) != work.item || kindOf(source) != kindOf(work.source)) {
							continue;
						}
						const HasTool has = toolFor(who, source);
						if (has == HasTool::No) {
							lacks = std::min(lacks.value_or(toolNamed(source)), toolNamed(source));
							continue;
						}
						cuttable = true;
						if ((!way || tool != HasTool::Yes) && std::ranges::any_of(who.memory->worldEntitiesOfDef(source), hasWay)) {
							if (!way || has > tool || (has == tool && toolNamed(source) < taking)) {
								tool = has;
								taking = toolNamed(source);
							}
							way = true;
						}
					}
				}
				if (!cuttable) {
					return lacks.has_value() ? Sighting{.standing = Standing::NoTool, .tool = *lacks} : Sighting{};
				}
			} else if (work.item != 0) {
				// What a storage container holds the whole colony knows.
				const auto	piles = who.memory != nullptr ? who.memory->worldEntitiesOfDef(work.item) : std::span<const PlaceKey>{};
				const auto* actions = canHaveOwner(definitions.getDefinitionById(work.item)) ? world.tryGetSystem<ActionSystem>() : nullptr;
				// Somebody's own thing lying there is not what the work takes.
				const auto shared = [&](const PlaceKey& key) {
					return actions == nullptr || actions->loosePiles().mayHoldShared(world, work.item, who.memory->getWorldEntity(key)->position);
				};
				const auto known = [&](const PlaceKey& key) { return who.memory != nullptr && who.memory->getWorldEntity(key) != nullptr; };
				if (std::ranges::none_of(piles, shared) && work.stores.empty() && std::ranges::none_of(work.ownedPlaces, known)) {
					return {};
				}
				way = std::ranges::any_of(work.stores, hasWay) ||
					  std::ranges::any_of(work.ownedPlaces, [&](const PlaceKey& key) { return known(key) && hasWay(key); }) ||
					  std::ranges::any_of(piles, [&](const PlaceKey& key) { return shared(key) && hasWay(key); });
			} else {
				way = true;
			}
			// A cutter who may not carry the goods in leaves them where he cuts them.
			const auto* decisions = work.source != 0 ? world.tryGetSystem<AIDecisionSystem>() : nullptr;
			const auto* priorities = world.getComponent<WorkPriorities>(who.entity);
			const auto	hasWayTo = [&](const GoalTask& served, const GoalTask* root) {
				return hasWayToPlaced(served.destinationEntity, served.destinationPosition) ||
					   (decisions != nullptr && root != nullptr && decisions->carryingForbidden(priorities, *root, work.item));
			};
			way = way && (hasWayTo(goal, GoalTaskRegistry::Get().getGoal(work.rootGoalId)) ||
						  std::ranges::any_of(work.otherRoots, [&](uint64_t other) {
							  const GoalTask* root = GoalTaskRegistry::Get().getGoal(other);
							  return root != nullptr && hasWayTo(*root, root);
						  }));
		}
		const Standing standing = way ? lastDecisionOn(who, work, goal, tool) : Standing::NoWay;
		return {.standing = standing, .tool = standing == Standing::NoTool ? std::move(taking) : std::string{}};
	}

	WorkStalls::Standing WorkStalls::lastDecisionOn(const Colonist& who, const OpenWork& work, const GoalTask& goal, HasTool tool) const {
		std::optional<Standing> said;
		const auto				hear = [&](uint64_t goalId) {
			 const auto options = who.options.find(goalId);
			 if (options == who.options.end()) {
				 return;
			 }
			 for (const EvaluatedOption* option : options->second) {
				 // A mark's option names what its cut gives, which the mark doesn't.
				 if (option->chainItem != work.item && !goal.marked.has_value()) {
					 continue;
				 }
				 Standing standing = Standing::Able;
				 switch (option->status) {
					 case OptionStatus::Selected:
					 case OptionStatus::Available:
					 case OptionStatus::Reserved: break;
					 case OptionStatus::Regrowing: standing = Standing::NotReady; break;
					 // Hands full of what he is at work on are busy, not full. What he may carry in decides what room he needs.
					 case OptionStatus::NoRoom:
						 standing = who.yetToLook ? Standing::YetToLook : who.foundNoWork ? Standing::NoRoom : Standing::Able;
						 break;
					 // With no place named it only says that nothing was found, which is no word on the way there.
					 case OptionStatus::NoSource:
						 if (!option->targetPosition.has_value()) {
							 continue;
						 }
						 standing = Standing::NoWay;
						 break;
					 case OptionStatus::NoRowApplies:
					 case OptionStatus::Satisfied: continue;
				 }
				 said = std::max(said.value_or(standing), standing);
			 }
		};
		hear(work.goalId);
		// Goods are hauled for the goal that asks for them, and carried in for its root.
		if (work.item != 0 && work.source == 0 && work.rootGoalId != work.goalId) {
			hear(work.rootGoalId);
		}
		std::ranges::for_each(work.otherRoots, hear);
		// With work to do he was offered only what could outrank it. With none he was offered all he could get to, but
		// for a cut whose tool he has no room for, or others are getting.
		const Standing passedOver = tool == HasTool::NoRoom		 ? Standing::NoRoom
									: tool == HasTool::OthersGet ? Standing::NoTool
																 : Standing::NoWay;
		return said.value_or(who.yetToLook ? Standing::YetToLook : who.foundNoWork ? passedOver : Standing::Able);
	}

} // namespace ecs
