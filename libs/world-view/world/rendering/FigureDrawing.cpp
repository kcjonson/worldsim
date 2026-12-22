#include "FigureDrawing.h"

#include "world/rendering/PackagedLayout.h"
#include "world/rendering/PileLayout.h"
#include "world/rendering/TemplateBounds.h"

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/TurnQuanta.h>
#include <assets/figure/FigureSlices.h>
#include <assets/ViewConfig.h>
#include <assets/placement/WorldDepthSort.h>
#include <ecs/PlaceKey.h>
#include <ecs/World.h>
#include <ecs/components/AnimationState.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Posture.h>
#include <ecs/components/Transform.h>
#include <cedar/utils/Log.h>
#include <core/Vec2i64.h>
#include <random/HashNoise.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>

namespace worldview {

	namespace {

		constexpr float kMovingSpeed = 0.05F; // m/s; slower is standing
		constexpr float kTurnRadiansPerSecond = 540.0F * std::numbers::pi_v<float> / 180.0F;
		constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
		// Steps a pixel a metre of the level's density. A foot's swing moves two pixels a step at the level's own
		// density and a shoulder's arc under one; a turn is eased nine degrees a frame, so a finer turn step is never
		// seen in one. Few enough that a level's whole walk (every phase at every turn) is kept at the default zoom.
		// A walk's cycle is 44 frames at 60 a second, so more than 32 phase steps are poses no frame shows; 64 turn
		// steps leave a walker's facing under three degrees off his heading.
		constexpr float	   kPhaseStepsPerDensity = 2.0F / 3.0F;
		constexpr float	   kTurnStepsPerDensity = 4.0F / 3.0F;
		constexpr uint32_t kLeastPhaseSteps = 8;
		constexpr uint32_t kMostPhaseSteps = 32;
		constexpr uint32_t kLeastTurnSteps = 16;
		constexpr uint32_t kMostTurnSteps = 64;
		// Trimming lets go of this share of the bound, so a full cache is not trimmed every frame.
		constexpr size_t kTrimDivisor = 4;
		// Shapes kept before the least lately asked for are let go: a selected walker's cycle at the default zoom is
		// 16 of them a heading.
		constexpr size_t kShapesKept = 256;
		// A figure is in view while its origin is within this many of its heights of the ground the camera shows:
		// lying, a figure and the cloth over it reach a height from its origin, and standing it rises less up the screen.
		constexpr float kReachHeights = 1.5F;
		// Cloths kept before the least lately worn are let go. A cloth is a few dozen shapes, and one let go while its
		// sleeper still lies off the screen costs a run of its script when the camera comes back to him, so the bound
		// is by count, far above a colony's beds, and not by time.
		constexpr size_t kClothsKept = 512;
		// Looks kept before those no figure of the frame has are let go. A look is a resolved body, a few kilobytes,
		// so this is far above a colony's people and only stops the table growing without end as they come and go.
		constexpr size_t kLooksKept = 256;

		uint16_t steps(float perDensity, float pixelsPerMeter, uint32_t least, uint32_t most) {
			const auto wanted = static_cast<uint32_t>(std::ceil(std::max(perDensity * pixelsPerMeter, 1.0F)));
			return static_cast<uint16_t>(std::clamp(std::bit_ceil(wanted), least, most));
		}

		/// The nearest of `count` steps round a cycle to `share` of it.
		uint16_t stepOf(float share, uint16_t count) {
			const float wrapped = share - std::floor(share);
			return static_cast<uint16_t>(static_cast<uint32_t>(std::lround(wrapped * static_cast<float>(count))) % count);
		}

		int32_t millimeters(float meters) {
			return static_cast<int32_t>(std::lround(meters * 1000.0F));
		}

		bool holdsOnePose(const assets::ClipDef& clip) {
			return std::ranges::all_of(clip.drives, [](const assets::ClipDrive& drive) { return drive.amp == 0.0F; });
		}

		/// The item a key's figure sits in, as the figure's own frame has it; none for a key that sits in nothing.
		std::optional<assets::FigureSeat> seatOf(const FigureKey& key) {
			if (key.seat == nullptr) {
				return std::nullopt;
			}
			assets::AssetRegistry&	  registry = assets::AssetRegistry::Get();
			// The registry builds a parts def's layout on first ask, and a seat is a parts def's.
			const assets::ItemLayout* layout = registry.stripLayout(registry.templateId(key.seat->defName, {}), key.seatTurnQuanta);
			return assets::figureSeat(
				*key.seat->parts, layout->layout, assets::turnRadiansFromQuanta(key.seatTurnQuanta),
				glm::vec2{static_cast<float>(key.seatAcrossMillimeters), static_cast<float>(key.seatAlongMillimeters)} / 1000.0F
			);
		}

		/// What a key's figure carries; none for a key that carries nothing.
		std::optional<assets::FigureCarried> carriedOf(const FigureKey& key) {
			if (key.carriedHalfWidthMillimeters == 0) {
				return std::nullopt;
			}
			return assets::FigureCarried{
				.halfWidth = static_cast<float>(key.carriedHalfWidthMillimeters) / 1000.0F,
				.halfDepth = static_cast<float>(key.carriedHalfDepthMillimeters) / 1000.0F,
				.halfHeight = static_cast<float>(key.carriedHalfHeightMillimeters) / 1000.0F,
				.turns = key.carriedTurns,
			};
		}

		/// What a key's mesh is built from, at the key's own steps. `seat` is seatOf's for the key and `carried`
		/// carriedOf's.
		assets::FigureMeshArgs meshArgs(
			const FigureKey& key, const assets::FigureLook& look, const assets::CoverCloth* cloth, const std::optional<assets::FigureSeat>& seat,
			const std::optional<assets::FigureCarried>& carried
		) {
			const float density = key.figure->detailLevels[key.level];
			return {
				.figure = *key.figure,
				.body = look.body,
				.outfit = look.outfit,
				.clip = *key.clip,
				.phase = static_cast<float>(key.phaseStep) / static_cast<float>(figurePhaseSteps(density)),
				.turnRadians = figureTurn(key),
				.pins =
					{
						.restTop = static_cast<float>(key.restTopMillimeters) / 1000.0F,
						.handSurface = key.handSurfaceMillimeters == FigureKey::kNoHandSurface
										   ? std::nullopt
										   : std::optional<float>(static_cast<float>(key.handSurfaceMillimeters) / 1000.0F),
						.handForward = static_cast<float>(key.handForwardMillimeters) / 1000.0F,
					},
				.cloth = cloth,
				.seat = seat.has_value() ? &*seat : nullptr,
				.carried = carried.has_value() ? &*carried : nullptr,
				.posture = key.posture,
				.level = key.level,
				.view = assets::GameViewConfig::Get().config(),
			};
		}

		/// Whether two keys' meshes are cut among the strips of one seat alike: neither seated in an item, or both in
		/// the same one at the same turn and place.
		bool sameSeat(const FigureKey& one, const FigureKey& other) {
			return one.seat == other.seat &&
				   (one.seat == nullptr || (one.seatTurnQuanta == other.seatTurnQuanta && one.seatAcrossMillimeters == other.seatAcrossMillimeters &&
											one.seatAlongMillimeters == other.seatAlongMillimeters && one.restTurnRadians == other.restTurnRadians));
		}

		/// Whether two keys' meshes are cut about one carried thing alike: neither carrying, or both the same box.
		bool sameCarried(const FigureKey& one, const FigureKey& other) {
			return one.carriedHalfWidthMillimeters == other.carriedHalfWidthMillimeters && one.carriedHalfDepthMillimeters == other.carriedHalfDepthMillimeters &&
				   one.carriedHalfHeightMillimeters == other.carriedHalfHeightMillimeters && one.carriedTurns == other.carriedTurns;
		}

		// Where what a figure lying on the ground still has is set down, from where he lies: past him from the viewer.
		constexpr glm::vec2 kSetDownFromFigure{0.0F, -0.55F};

		// A pile lies flat across the arms: it is this share of its sprite's lesser side thick.
		constexpr float kPileThicknessShare = 0.3F;

		/// What `entity` carries in both arms (section 4.11), from what the sim already holds: a packaged thing he has
		/// lifted is the crate it is on the ground, and an armful, one two-hand good mirrored in both hands, is the
		/// pile it would be there. Anything else he has (in one hand, on the belt, in the pack) is not drawn.
		struct CarriedThing {
			std::vector<std::pair<assets::EntitySprite, cedar::Rect>> sprites; ///< about the thing's middle, each with its template's box
			assets::FigureCarried									   box;
		};
		std::optional<CarriedThing> carriedBy(ecs::World& world, ecs::EntityID entity) {
			const auto* inventory = world.getComponent<ecs::Inventory>(entity);
			if (inventory == nullptr) {
				return std::nullopt;
			}
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			CarriedThing		   thing;
			if (inventory->carryingPackagedEntity.has_value()) {
				const auto* appearance = world.getComponent<ecs::Appearance>(static_cast<ecs::EntityID>(*inventory->carryingPackagedEntity));
				if (appearance == nullptr) {
					return std::nullopt;
				}
				// The crate is a picture that faces the viewer: its height on the screen is the depth and the height of
				// the box it stands for, taken as equal, under the view's height rule.
				const cedar::Rect	 crate{-kCrateWidth / 2.0F, -kCrateHeight / 2.0F, kCrateWidth, kCrateHeight};
				const PackagedLayout layout = packagedLayout(
					{0.0F, kCrateHeight / 2.0F}, appearance->defName, appearance->scale, appearance->colorTint,
					templateBounds(registry.getTemplate(registry.templateId(appearance->defName, {})))
				);
				thing.sprites = {{layout.crateBack, crate}, {layout.item, cedar::Rect{0.0F, 0.0F, 0.0F, 0.0F}}, {layout.crateFront, crate}};
				const float side = kCrateHeight / (1.0F + assets::GameViewConfig::Get().config().heightRatio) / 2.0F;
				thing.box = {.halfWidth = kCrateWidth / 2.0F, .halfDepth = side, .halfHeight = side, .turns = false};
				return thing;
			}
			if (!inventory->leftHand.has_value() || !inventory->rightHand.has_value() || inventory->leftHand->defName != inventory->rightHand->defName ||
				!ecs::itemIsTwoHand(registry, inventory->leftHand->defName)) {
				return std::nullopt;
			}
			const std::string& defName = inventory->leftHand->defName;
			const uint32_t	   templateId = registry.templateId(defName, {});
			const cedar::Rect  bounds = templateBounds(registry.getTemplate(templateId));
			if (bounds.width <= 0.0F || bounds.height <= 0.0F) {
				return std::nullopt;
			}
			const PileLayout pile = pileLayout(
				{0.0F, 0.0F}, defName, templateId, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}, bounds, pileItem(registry.getDefinition(defName)), inventory->leftHand->quantity
			);
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};
			for (size_t index = 0; index < pile.count; ++index) {
				low = glm::min(low, pile.sprites[index].position + glm::vec2{bounds.x, bounds.y});
				high = glm::max(high, pile.sprites[index].position + glm::vec2{bounds.x + bounds.width, bounds.y + bounds.height});
			}
			for (size_t index = 0; index < pile.count; ++index) {
				assets::EntitySprite sprite = pile.sprites[index];
				sprite.position -= (low + high) / 2.0F;
				thing.sprites.emplace_back(std::move(sprite), bounds);
			}
			thing.box = {
				.halfWidth = (high.x - low.x) / 2.0F,
				.halfDepth = (high.y - low.y) / 2.0F,
				.halfHeight = kPileThicknessShare * std::min(bounds.width, bounds.height),
				.turns = true,
			};
			return thing;
		}

		/// Whether a strip of the seat of `key`'s figure, drawn after his slice `slice`, is drawn at `local`, in
		/// metres from his origin: the chair's rail over the back of a sitter who faces away.
		bool seatDrawnOver(const FigureKey& key, const assets::FigureSlice& slice, glm::vec2 local) {
			if (slice.afterItem) {
				return false;
			}
			assets::AssetRegistry&	  registry = assets::AssetRegistry::Get();
			const assets::ItemLayout* layout = registry.stripLayout(registry.templateId(key.seat->defName, {}), key.seatTurnQuanta);
			const glm::vec2 fromSeat = local - glm::vec2{static_cast<float>(key.seatAcrossMillimeters), static_cast<float>(key.seatAlongMillimeters)} / 1000.0F;
			const auto		regions = assets::stripRegions(
				 *key.seat->parts, layout->layout, assets::turnRadiansFromQuanta(key.seatTurnQuanta), assets::GameViewConfig::Get().config()
			 );
			for (size_t strip = slice.before ? 0 : slice.layoutStrip + 1; strip < regions.size(); ++strip) {
				if (assets::distanceOutsideStrip(regions[strip], fromSeat) <= 0.0F) {
					return true;
				}
			}
			return false;
		}

		/// The key every step and turn of `key`'s cycle fails under when one does.
		FigureKey failureOf(FigureKey key) {
			key.phaseStep = 0;
			key.turnStep = 0;
			key.restTurnRadians.reset();
			return key;
		}

		/// Lets the least lately used of `kept` go once it holds more than `most`, down to under it by a margin.
		template <typename Map>
		void trimLeastUsed(Map& kept, size_t most) {
			if (kept.size() <= most) {
				return;
			}
			std::vector<std::pair<uint64_t, typename Map::key_type>> byUse;
			byUse.reserve(kept.size());
			for (const auto& [key, entry] : kept) {
				byUse.emplace_back(entry.usedFrame, key);
			}
			std::ranges::sort(byUse, [](const auto& first, const auto& second) { return first.first < second.first; });
			for (size_t oldest = 0; kept.size() > most - most / kTrimDivisor; ++oldest) {
				kept.erase(byUse[oldest].second);
			}
		}

	} // namespace

	uint16_t figurePhaseSteps(float levelPixelsPerMeter) {
		return steps(kPhaseStepsPerDensity, levelPixelsPerMeter, kLeastPhaseSteps, kMostPhaseSteps);
	}

	uint16_t figureTurnSteps(float levelPixelsPerMeter) {
		return steps(kTurnStepsPerDensity, levelPixelsPerMeter, kLeastTurnSteps, kMostTurnSteps);
	}

	float figureTurn(const FigureKey& key) {
		return key.restTurnRadians.value_or(
			static_cast<float>(key.turnStep) * kFullTurn / static_cast<float>(figureTurnSteps(key.figure->detailLevels[key.level]))
		);
	}

	size_t FigureKeyHash::operator()(const FigureKey& key) const {
		size_t	   hash = std::hash<const void*>{}(key.figure);
		const auto mix = [&hash](size_t value) { hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2); };
		mix(key.person);
		mix(std::hash<const void*>{}(key.clip));
		mix(std::hash<const void*>{}(key.posture));
		mix((static_cast<size_t>(key.phaseStep) << 24) | (static_cast<size_t>(key.turnStep) << 8) | key.level);
		mix(static_cast<size_t>(static_cast<uint32_t>(key.restTopMillimeters)));
		mix(static_cast<size_t>(static_cast<uint32_t>(key.handSurfaceMillimeters)));
		mix(static_cast<size_t>(static_cast<uint32_t>(key.handForwardMillimeters)));
		mix(std::hash<float>{}(key.restTurnRadians.value_or(-1.0F)));
		mix(std::hash<const void*>{}(key.cover));
		mix(key.coverSeed);
		mix(std::hash<const void*>{}(key.seat));
		mix((static_cast<size_t>(key.seatTurnQuanta) << 32) ^ (static_cast<size_t>(static_cast<uint32_t>(key.seatAcrossMillimeters)) << 16) ^
			static_cast<size_t>(static_cast<uint32_t>(key.seatAlongMillimeters)));
		mix((static_cast<size_t>(static_cast<uint32_t>(key.carriedHalfWidthMillimeters)) << 32) ^
			(static_cast<size_t>(static_cast<uint32_t>(key.carriedHalfDepthMillimeters)) << 16) ^
			(static_cast<size_t>(static_cast<uint32_t>(key.carriedHalfHeightMillimeters)) << 1) ^ static_cast<size_t>(key.carriedTurns));
		return hash;
	}

	size_t FigureDrawing::ClothKeyHash::operator()(const ClothKey& key) const {
		size_t	   hash = std::hash<const void*>{}(key.cover);
		const auto mix = [&hash](size_t value) { hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2); };
		mix(std::hash<const void*>{}(key.figure));
		mix(key.person);
		mix(std::hash<const void*>{}(key.clip));
		mix(static_cast<size_t>(static_cast<uint32_t>(key.restTopMillimeters)));
		mix(key.seed);
		return hash;
	}

	size_t FigureDrawing::PersonHash::operator()(const Person& person) const {
		size_t	   hash = std::hash<const void*>{}(person.figure);
		const auto mix = [&hash](size_t value) { hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2); };
		if (person.body.has_value()) {
			const ecs::Body& body = *person.body;
			for (const ecs::BodyField& field : ecs::kBodyFields) {
				mix(std::hash<float>{}(body.*field.value));
			}
			mix((static_cast<size_t>(body.skin) << 16) | (static_cast<size_t>(body.hairColor) << 8) | static_cast<size_t>(body.beard));
			mix(std::hash<std::string>{}(body.hairStyle));
		}
		if (person.worn.has_value()) {
			for (const ecs::Worn::Garment& garment : person.worn->garments) {
				mix(std::hash<std::string>{}(garment.defName));
				for (const cedar::Color& color : garment.colors) {
					mix(std::hash<float>{}(color.r + 2.0F * color.g + 4.0F * color.b));
				}
			}
		}
		return hash;
	}

	void FigureDrawing::beginFrame(const Frame& newFrame) {
		frame = newFrame;
		++frameIndex;
		frameCounters = {.meshBuildsTotal = meshBuilds, .coverScriptRunsTotal = coverScriptRuns};
		// A cleared registry frees its figure defs, and a new def may stand where an old one did. A mesh is built under
		// the view config (the height ratio, the outline), so a change of it leaves every mesh and shape stale.
		const uint64_t generation = assets::AssetRegistry::Get().generation();
		const uint64_t revision = assets::GameViewConfig::Get().revision();
		if (generation != registryGeneration) {
			looks.clear();
			refused.clear();
			// A reload may have changed a cover's script or its attributes. A view config changes how a cloth is
			// drawn, not its shapes, so the cloths outlive that.
			cloths.clear();
			coverWaits.clear();
			coverScripts.clear();
			failedCovers.clear();
		}
		if (generation != registryGeneration || revision != viewRevision) {
			registryGeneration = generation;
			viewRevision = revision;
			cache.clear();
			failed.clear();
			held.clear();
			shapes.clear();
			cacheBytes = 0;
		}
	}

	const FigureDrawing::Look* FigureDrawing::lookOf(ecs::EntityID entity, const assets::AssetDefinition& def, const ecs::Body* body, const ecs::Worn* worn) {
		// Nearly always who he was last frame, which is told without copying what he wears.
		const auto same = [](const auto& kept, const auto* now) { return kept.has_value() ? now != nullptr && *kept == *now : now == nullptr; };
		if (const auto mine = held.find(entity); mine != held.end() && mine->second.look != nullptr) {
			const Look&	  last = *mine->second.look;
			const Person& who = *last.who;
			if (who.figure == def.figure.get() && same(who.body, body) && same(who.worn, worn)) {
				last.usedFrame = frameIndex;
				return &last;
			}
		}
		Person person{
			.figure = def.figure.get(),
			.body = body != nullptr ? std::optional<ecs::Body>(*body) : std::nullopt,
			.worn = worn != nullptr ? std::optional<ecs::Worn>(*worn) : std::nullopt,
		};
		if (const auto found = looks.find(person); found != looks.end()) {
			found->second.usedFrame = frameIndex;
			return &found->second;
		}
		const assets::FigureDef& figure = *def.figure;
		Look					 look{.drawn = *assets::figureLook(def, assets::AssetRegistry::Get()), .usedFrame = frameIndex};
		if (body != nullptr) {
			look.drawn.body = assets::resolveBody(figure, ecs::bodyParameters(*body, figure));
			// Once a person, when his look is made: a style a reload or a mod took out of the hair file.
			if (figure.hair.style(body->hairStyle) == nullptr) {
				LOG_WARNING(Engine, "A colonist's hair style '%s' is not in %s's hair file: drawn with no hair", body->hairStyle.c_str(), def.defName.c_str());
			}
		}
		if (worn != nullptr) {
			look.drawn.garments.clear();
			look.drawn.outfit.clear();
			for (const ecs::Worn::Garment& garment : worn->garments) {
				assets::wearGarment(look.drawn, assets::AssetRegistry::Get(), garment.defName, garment.colors);
			}
		}
		if (body != nullptr || worn != nullptr) {
			look.person = ++peopleNumbered;
		}
		if (!figure.skeleton.limbs.empty()) {
			look.legLength = look.drawn.body.boneLengths[assets::SkeletonDef::limbBone(0, 0)] + look.drawn.body.boneLengths[assets::SkeletonDef::limbBone(0, 1)];
		}
		look.lyingLength = look.drawn.body.boneLengths[assets::SkeletonDef::kSpineBone] + look.drawn.body.boneLengths[assets::SkeletonDef::kNeckBone];
		look.reach = kReachHeights * look.drawn.body.parameters.height;
		const auto kept = looks.emplace(std::move(person), std::move(look)).first;
		kept->second.who = &kept->first;
		return &kept->second;
	}

	const assets::CoverCloth* FigureDrawing::clothOf(const FigureKey& key) {
		if (key.cover == nullptr) {
			return nullptr;
		}
		const auto found = cloths.find(
			{.cover = key.cover, .figure = key.figure, .person = key.person, .clip = key.clip, .restTopMillimeters = key.restTopMillimeters, .seed = key.coverSeed}
		);
		if (found == cloths.end()) {
			return nullptr;
		}
		found->second.usedFrame = frameIndex;
		return found->second.cloth.get();
	}

	bool FigureDrawing::clothReady(const ClothKey& key, const Look& look) {
		if (const auto found = cloths.find(key); found != cloths.end()) {
			found->second.usedFrame = frameIndex;
			return true;
		}
		CoverWait& mine = coverWaits.try_emplace(key, CoverWait{.since = frameIndex}).first->second;
		mine.asked = frameIndex;
		// The frame's run goes to whoever has waited longest of those still waiting: drawn this frame, or last frame
		// and not reached yet in this one. Of two that began together, the lower seed, so the order is not the map's.
		const bool first = frameCounters.coverScriptRuns < kCoverRunsPerFrame && std::ranges::none_of(coverWaits, [&](const auto& entry) {
			const CoverWait& other = entry.second;
			return &other != &mine && other.asked + 1 >= frameIndex && (other.since < mine.since || (other.since == mine.since && entry.first.seed < key.seed));
		});
		if (!first) {
			++frameCounters.coverRunsDeferred;
			return false;
		}
		const auto					began = std::chrono::steady_clock::now();
		const assets::CoverSleeper	sleeper = assets::coverSleeper(
			 *key.figure, look.drawn.body, look.drawn.outfit, *key.clip, {.restTop = static_cast<float>(key.restTopMillimeters) / 1000.0F}
		 );
		assets::CoverScript& script = coverScripts.try_emplace(key.cover, *key.cover).first->second;
		assets::CoverSpread	 spread = script.spread(sleeper, key.seed);
		frameCounters.coverScriptMicroseconds +=
			static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count());
		++frameCounters.coverScriptRuns;
		frameCounters.coverScriptRunsTotal = ++coverScriptRuns;
		Spread kept{.cloth = nullptr, .usedFrame = frameIndex};
		if (spread.error.empty()) {
			kept.cloth = std::make_unique<const assets::CoverCloth>(std::move(spread.cloth));
		} else if (std::ranges::find(failedCovers, key.cover) == failedCovers.end()) {
			failedCovers.push_back(key.cover);
			LOG_ERROR(Engine, "A cover's script failed, so its sleeper has no cover: %s", spread.error.c_str());
		}
		coverWaits.erase(key);
		cloths.emplace(key, std::move(kept));
		return true;
	}

	std::shared_ptr<const assets::PackedFigureMesh> FigureDrawing::built(const FigureKey& key, const Look& look) {
		const assets::CoverCloth*			   cloth = clothOf(key);
		const std::optional<assets::FigureSeat> seat = seatOf(key);
		const std::optional<assets::FigureCarried> carried = carriedOf(key);
		const auto							   began = std::chrono::steady_clock::now();
		const assets::FigureMesh			   whole = assets::buildFigureMesh(meshArgs(key, look.drawn, cloth, seat, carried));
		std::optional<assets::PackedFigureMesh> packed = whole.error.empty() ? assets::packFigureMesh(whole) : std::nullopt;
		frameCounters.buildMicroseconds +=
			static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count());
		if (!packed.has_value()) {
			// Not a mesh built, so it takes none of the frame's builds from the figures waiting.
			failed.insert(failureOf(key));
			const std::pair<const assets::FigureDef*, uint32_t> whose{key.figure, key.person};
			if (std::ranges::find(refused, whose) == refused.end()) {
				refused.push_back(whose);
				LOG_ERROR(
					Engine, "A figure's mesh was not built (person %u, clip %s): %s", key.person, key.clip->name.c_str(),
					whole.error.empty() ? "it reaches further from its origin than a kept mesh holds" : whole.error.c_str()
				);
			}
			return nullptr;
		}
		++frameCounters.meshesRebuilt;
		frameCounters.meshBuildsTotal = ++meshBuilds;
		const auto	 mesh = std::make_shared<const assets::PackedFigureMesh>(std::move(*packed));
		const size_t bytes = mesh->bytes();
		if (cache.try_emplace(key, Cached{.mesh = mesh, .bytes = bytes, .usedFrame = frameIndex}).second) {
			cacheBytes += bytes;
		}
		return mesh;
	}

	size_t FigureDrawing::record(
		ecs::World& world, ecs::EntityID entity, const assets::AssetDefinition& def, const ecs::CreaturePose& pose, std::vector<assets::EntitySprite>& records
	) {
		const auto* location = world.getComponent<ecs::Location>(entity);
		const Look* look = def.figure != nullptr ? lookOf(entity, def, world.getComponent<ecs::Body>(entity), world.getComponent<ecs::Worn>(entity)) : nullptr;
		if (look == nullptr || location == nullptr) {
			return 0;
		}
		const assets::FigureDef& figure = *look->drawn.figure;

		// The clip: the walk while it moves, else the clip of what it is doing, else standing (section 5.1).
		float speed = 0.0F;
		if (const auto* velocity = world.getComponent<ecs::Velocity>(entity)) {
			speed = glm::length(velocity->value);
		}
		const assets::ClipDef* clip = speed > kMovingSpeed ? figure.clip("walk") : !pose.motion.empty() ? figure.clip(pose.motion) : nullptr;
		if (clip == nullptr) {
			clip = figure.clip("stand");
		}
		// With both arms full he walks and stands holding it, whatever else he is doing on his feet. Lying down with
		// it still his, it is set down on the ground beside him; seated he has no arms for it, and it is not drawn.
		std::optional<CarriedThing> carried = clip->seated ? std::nullopt : carriedBy(world, entity);
		std::vector<CarriedSprite>	setDown;
		if (carried.has_value() && clip->lying) {
			for (auto& [sprite, bounds] : carried->sprites) {
				setDown.push_back({.sprite = std::move(sprite), .bounds = bounds});
			}
			carried.reset();
		}
		if (carried.has_value()) {
			const assets::ClipDef* holding = figure.clip(speed > kMovingSpeed ? "carry" : "hold");
			if (holding != nullptr && holding->hands == assets::ClipHands::Holding) {
				clip = holding;
			} else {
				carried.reset();
			}
		}

		// The phase and the eased turn live on the entity; one without the component stands still at its heading.
		ecs::AnimationState	 unkept;
		auto*				 kept = world.getComponent<ecs::AnimationState>(entity);
		ecs::AnimationState& animation = kept != nullptr ? *kept : unkept;
		const bool			 changedClip = animation.clip != clip->name;
		const assets::ClipDef* before = changedClip ? figure.clip(animation.clip) : clip;
		// Lying down, sitting down, or getting up is not a turn on the spot: it takes its turn at once.
		const bool laidOrRose = before == nullptr || before->lying != clip->lying || before->seated != clip->seated;
		if (changedClip) {
			animation.clip = clip->name;
			animation.phase = 0.0F;
			animation.timesLain += clip->lying && (before == nullptr || !before->lying) ? 1 : 0;
		}
		animation.phase += clip->period > 0.0F	 ? frame.seconds / clip->period
						   : look->legLength > 0.0F ? speed * frame.seconds / (clip->stride * look->legLength)
													: 0.0F;
		animation.phase -= std::floor(animation.phase);

		const auto* rotation = world.getComponent<ecs::Rotation>(entity);
		const float wantedTurn = pose.turnRadians.value_or((rotation != nullptr ? rotation->radians : 0.0F) - std::numbers::pi_v<float> / 2.0F);
		animation.turnRadians = animation.turnRadians.has_value() && !laidOrRose
									? ecs::easedTurn(*animation.turnRadians, wantedTurn, kTurnRadiansPerSecond * frame.seconds)
									: ecs::easedTurn(wantedTurn, wantedTurn, 0.0F);

		// The stance of his mood is laid over a clip that stands, walks, works, or sits; lying down he has none.
		const auto*				  stance = world.getComponent<ecs::Posture>(entity);
		const assets::PostureDef* posture = stance != nullptr && !stance->name.empty() && !clip->lying ? figure.posture(stance->name) : nullptr;

		const uint8_t level = assets::detailLevelFor(figure.detailLevels, frame.pixelsPerMeter);
		const float	  density = figure.detailLevels[level];
		const bool	  pinned = clip->hands == assets::ClipHands::Pinned && pose.handSurfaceMeters.has_value();
		const bool	  resting = clip->lying && pose.restsOn.has_value();
		// Seated in an item, he is drawn among its strips, at exactly its turn as it is.
		const assets::AssetDefinition* seat = clip->seated && pose.restsOn.has_value() ? assets::AssetRegistry::Get().getDefinitionById(pose.restsOn->defNameId) : nullptr;
		const glm::vec2 seatFromFigure = seat != nullptr ? world::offset(pose.point.value_or(location->point), pose.restsOn->position) : glm::vec2{0.0F};
		const int32_t	restTopMillimeters = resting || seat != nullptr ? millimeters(pose.restsOn->topMeters) : 0;
		const assets::UseCover* cover = resting ? pose.restsOn->cover : nullptr;
		// Who he is, where he lies, and which time this is: the same every frame he lies there, and whenever his
		// cloth is spread again, and not the next sleeper's or his own the next night.
		uint32_t coverSeed = 0;
		if (cover != nullptr) {
			const ecs::PlaceKey place = ecs::placeKey(pose.restsOn->position, pose.restsOn->defNameId);
			coverSeed = foundation::hash3(
				static_cast<int32_t>(static_cast<uint32_t>(entity)), static_cast<int32_t>(static_cast<uint32_t>(place.column)),
				static_cast<int32_t>(static_cast<uint32_t>(place.row)), 0x5EEDC10FU + animation.timesLain * 0x9E3779B9U
			);
			// Until his cloth is spread he is keyed, and so drawn, as a sleeper with no cover.
			if (!clothReady(
					{.cover = cover, .figure = &figure, .person = look->person, .clip = clip, .restTopMillimeters = restTopMillimeters, .seed = coverSeed}, *look
				)) {
				cover = nullptr;
				coverSeed = 0;
			}
		}
		const FigureKey key{
			.figure = &figure,
			.person = look->person,
			.clip = clip,
			.posture = posture,
			.phaseStep = holdsOnePose(*clip) ? uint16_t{0} : stepOf(animation.phase, figurePhaseSteps(density)),
			.turnStep = resting || seat != nullptr ? uint16_t{0} : stepOf(*animation.turnRadians / kFullTurn, figureTurnSteps(density)),
			.restTopMillimeters = restTopMillimeters,
			.handSurfaceMillimeters = pinned ? millimeters(*pose.handSurfaceMeters) : FigureKey::kNoHandSurface,
			.handForwardMillimeters = pinned ? millimeters(pose.handForwardMeters) : 0,
			.restTurnRadians = resting || seat != nullptr ? std::optional<float>(ecs::easedTurn(wantedTurn, wantedTurn, 0.0F)) : std::nullopt,
			.cover = cover,
			.coverSeed = coverSeed,
			.seat = seat,
			.seatTurnQuanta = seat != nullptr ? assets::turnQuantaFromRadians(pose.restsOn->turnRadians) : 0,
			.seatAcrossMillimeters = millimeters(seatFromFigure.x),
			.seatAlongMillimeters = millimeters(seatFromFigure.y),
			.level = level,
			.carriedHalfWidthMillimeters = carried.has_value() ? std::max(1, millimeters(carried->box.halfWidth)) : 0,
			.carriedHalfDepthMillimeters = carried.has_value() ? millimeters(carried->box.halfDepth) : 0,
			.carriedHalfHeightMillimeters = carried.has_value() ? millimeters(carried->box.halfHeight) : 0,
			.carriedTurns = carried.has_value() && carried->box.turns,
		};

		Held& mine = held[entity];
		mine.frame = frameIndex;
		mine.look = look;
		mine.ground = world::offset(frame.origin, pose.point.value_or(location->point));
		mine.atPosePoint = pose.point.has_value();
		mine.restingKey = restingDrawKey(pose, frame.origin);
		mine.carried = std::move(setDown);
		mine.carriedTurns = carried.has_value() && carried->box.turns;
		if (carried.has_value()) {
			for (auto& [sprite, bounds] : carried->sprites) {
				mine.carried.push_back({.sprite = std::move(sprite), .bounds = bounds});
			}
		}
		if (seat != nullptr) {
			mine.seatY = world::offset(frame.origin, pose.restsOn->position).y;
		}
		mine.inView = mine.ground.x + look->reach >= frame.visibleLow.x && mine.ground.x - look->reach <= frame.visibleHigh.x &&
					  mine.ground.y + look->reach >= frame.visibleLow.y && mine.ground.y - look->reach <= frame.visibleHigh.y;
		// A mesh a figure out of view draws is not marked used, so the table can let it go.
		const auto take = [&](const FigureKey& at, Cached& cached) {
			if (mine.inView) {
				cached.usedFrame = frameIndex;
			}
			mine.mesh = cached.mesh;
			mine.key = at;
			mine.meshLook = look;
		};
		if (const auto found = cache.find(key); found != cache.end()) {
			take(key, found->second);
			mine.waitingSince = 0;
		} else if (!mine.inView || (mine.mesh != nullptr && mine.key == key) || failed.contains(failureOf(key))) {
			// Out of view, or holding its own mesh though the table let it go, or wanting one that cannot be built:
			// it keeps what it holds.
			mine.waitingSince = 0;
		} else if (mine.mesh == nullptr || mine.key.clip->lying != clip->lying || !sameSeat(mine.key, key) || !sameCarried(mine.key, key)) {
			// Nothing to draw meanwhile, or a mesh that stands where this one lies, or one cut among the strips of a
			// seat he is not in as this one is, or one that holds another thing than he does, or none, so what he
			// picks up or puts down is drawn in his arms or out of them from that frame: built whatever the frame has built. A mesh that cannot be built
			// leaves him the one he holds.
			if (std::shared_ptr<const assets::PackedFigureMesh> mesh = built(key, *look)) {
				mine.mesh = std::move(mesh);
				mine.key = key;
				mine.meshLook = look;
			}
			mine.waitingSince = 0;
		} else {
			mine.wanted = key;
			if (mine.waitingSince == 0) {
				mine.waitingSince = frameIndex;
			}
			// A step of the cycle either side of his is nearer his pose than the mesh he holds.
			if (const uint16_t phases = figurePhaseSteps(density); !holdsOnePose(*clip)) {
				for (const uint16_t step : {static_cast<uint16_t>((key.phaseStep + 1) % phases), static_cast<uint16_t>((key.phaseStep + phases - 1) % phases)}) {
					FigureKey beside = key;
					beside.phaseStep = step;
					if (const auto found = cache.find(beside); found != cache.end()) {
						take(beside, found->second);
						break;
					}
				}
			}
		}
		if (mine.mesh == nullptr) {
			return 0;
		}
		place(mine);
		// The records are finished once every figure is in (finish): a seated figure has one a slice, and a figure
		// carrying something the two runs of his mesh with the thing's sprites between. A mesh he holds from before he
		// picked it up, out of view, has no place for it. What a figure lying on the ground has set down is under him.
		const bool carrying = mine.mesh->carry.has_value();
		mine.carriedDrawn = carrying || (mine.key.clip->lying && mine.mesh->slices.empty()) ? mine.carried.size() : 0;
		const size_t count = carrying ? 2 + mine.carriedDrawn : mine.carriedDrawn + std::max<size_t>(1, mine.mesh->slices.size());
		for (size_t slice = 0; slice < count; ++slice) {
			assets::EntitySprite& placed = records.emplace_back();
			placed.position = mine.position;
			placed.anchorY = mine.anchorY;
			placed.figureMesh = mine.mesh.get();
		}
		return count;
	}

	float FigureDrawing::sliceKey(const Held& mine, const assets::FigureSlice& slice) {
		const float strip = assets::computeAnchorY(mine.seatY, slice.anchorLocalY, 1.0F);
		const float stands = mine.position.y + slice.frontY;
		if (slice.before) {
			return std::min(std::nextafter(strip, -std::numeric_limits<float>::infinity()), stands);
		}
		const float after = std::nextafter(strip, std::numeric_limits<float>::infinity());
		return slice.afterItem ? std::max(after, stands) : after;
	}

	float FigureDrawing::drawnKey(const Held& mine, const assets::FigureSlice& slice) {
		const auto same = std::ranges::find_if(mine.mesh->slices, [&](const assets::FigureSlice& drawn) { return drawn.sameKey(slice); });
		const auto index = static_cast<size_t>(same - mine.mesh->slices.begin());
		return index < mine.sliceKeys.size() ? mine.sliceKeys[index] : sliceKey(mine, slice);
	}

	assets::EntitySprite FigureDrawing::carriedSprite(const Held& mine, const CarriedSprite& carried) {
		assets::EntitySprite sprite = carried.sprite;
		sprite.anchorY = mine.anchorY;
		if (!mine.mesh->carry.has_value()) {
			sprite.position += mine.position + kSetDownFromFigure;
			return sprite;
		}
		const float turn = mine.carriedTurns ? figureTurn(mine.key) : 0.0F;
		// About the thing's middle, as the figure's own joints are turned (FigurePose).
		const glm::vec2 offset{
			sprite.position.x * std::cos(turn) - sprite.position.y * std::sin(turn), sprite.position.x * std::sin(turn) + sprite.position.y * std::cos(turn)
		};
		sprite.position = mine.position + mine.mesh->carry->point + offset;
		sprite.rotation = turn;
		return sprite;
	}

	void FigureDrawing::place(Held& mine) const {
		const FigureKey& drawn = mine.key;
		const bool		 lying = drawn.clip->lying;
		mine.position = mine.ground;
		if (lying && !mine.atPosePoint) {
			// The mesh of a lying figure is about its head; asleep where he stood, his hips stay where he stood.
			const float turn = figureTurn(drawn);
			mine.position -= glm::vec2{-std::sin(turn), std::cos(turn)} * mine.look->lyingLength;
		}
		mine.anchorY = mine.restingKey.value_or(assets::figureAnchorY(mine.position.y, lying, mine.mesh->frontGroundY));
		mine.standing = !lying && !mine.restingKey.has_value();
	}

	void FigureDrawing::buildWaiting() {
		const auto waits = [this](const Held& mine) { return mine.frame == frameIndex && mine.waitingSince != 0; };
		while (frameCounters.meshesRebuilt < kBuildsPerFrame) {
			Held* longest = nullptr;
			for (auto& [entity, mine] : held) {
				if (waits(mine) && (longest == nullptr || mine.waitingSince < longest->waitingSince)) {
					longest = &mine;
				}
			}
			if (longest == nullptr) {
				break;
			}
			// A mesh that cannot be built is tried once: whoever else waits for it stops waiting unbuilt.
			std::shared_ptr<const assets::PackedFigureMesh> mesh =
				failed.contains(failureOf(longest->wanted)) ? nullptr : built(longest->wanted, *longest->look);
			longest->waitingSince = 0;
			if (mesh == nullptr) {
				continue;
			}
			// Every figure waiting at that key has it now.
			for (auto& [entity, mine] : held) {
				if ((&mine == longest || waits(mine)) && mine.wanted == longest->wanted) {
					mine.waitingSince = 0;
					// His records of this frame are one a slice of the mesh he holds, so a mesh cut into another
					// number of them is his from the next frame, out of the table.
					if (mine.mesh->slices.size() != mesh->slices.size() || mine.mesh->carry.has_value() != mesh->carry.has_value()) {
						continue;
					}
					mine.mesh = mesh;
					mine.key = mine.wanted;
					mine.meshLook = mine.look;
					mine.waitingSince = 0;
					place(mine);
				}
			}
		}
		for (auto& [entity, mine] : held) {
			if (waits(mine)) {
				++frameCounters.meshesDeferred;
				if (const auto kept = cache.find(mine.key); kept != cache.end()) {
					kept->second.usedFrame = frameIndex;
				}
			}
		}
	}

	void FigureDrawing::finish(std::span<const Drawn> figures, std::span<assets::EntitySprite> records, std::span<const assets::GroundSpan> spans) {
		// Figures keyed off their own origins, after an item: these can be left at one key.
		struct AfterAnItem {
			Held*		  figure = nullptr;
			ecs::EntityID entity = 0;
		};
		std::vector<AfterAnItem> afterItems;
		// Every slice of every seated figure. Two sitters on chairs in a row have slices at one key, so each is
		// given a key of its own, in the order of their keys and then of the figures.
		struct SliceAt {
			float		  key = 0.0F;
			ecs::EntityID entity = 0;
			Held*		  figure = nullptr;
			size_t		  slice = 0;
		};
		std::vector<SliceAt> slicesAt;
		for (const Drawn& drawn : figures) {
			const auto found = held.find(drawn.entity);
			if (found == held.end() || found->second.mesh == nullptr) {
				continue;
			}
			Held& mine = found->second;
			frameCounters.orderLoops += static_cast<uint32_t>(mine.mesh->orderLoops);
			mine.sliceKeys.assign(mine.mesh->slices.size(), 0.0F);
			if (!mine.mesh->slices.empty()) {
				for (size_t slice = 0; slice < mine.mesh->slices.size(); ++slice) {
					slicesAt.push_back({.key = sliceKey(mine, mine.mesh->slices[slice]), .entity = drawn.entity, .figure = &mine, .slice = slice});
				}
				continue;
			}
			if (mine.standing) {
				mine.anchorY = assets::figureKeyBeside(mine.position.y, mine.position.x + mine.mesh->minX, mine.position.x + mine.mesh->maxX, spans);
			}
			if (mine.restingKey.has_value() || (mine.standing && mine.anchorY != mine.position.y)) {
				afterItems.push_back({&mine, drawn.entity});
			}
		}
		// The stream's sort keeps equal keys in the order the entities came, which is no order of depth. Whoever
		// rests on the item is under whoever stands by it, and of those the one further south is in front.
		std::ranges::sort(afterItems, [](const AfterAnItem& first, const AfterAnItem& second) {
			const Held& one = *first.figure;
			const Held& other = *second.figure;
			if (one.anchorY != other.anchorY) {
				return one.anchorY < other.anchorY;
			}
			if (one.standing != other.standing) {
				return other.standing;
			}
			if (one.position.y != other.position.y) {
				return one.position.y < other.position.y;
			}
			return first.entity < second.entity;
		});
		std::ranges::sort(slicesAt, [](const SliceAt& first, const SliceAt& second) {
			return std::tie(first.key, first.entity, first.slice) < std::tie(second.key, second.entity, second.slice);
		});
		std::vector<float> sliceKeys;
		sliceKeys.reserve(slicesAt.size());
		for (SliceAt& at : slicesAt) {
			if (!sliceKeys.empty() && at.key <= sliceKeys.back()) {
				at.key = std::nextafter(sliceKeys.back(), std::numeric_limits<float>::infinity());
			}
			at.figure->sliceKeys[at.slice] = at.key;
			sliceKeys.push_back(at.key);
		}
		float last = std::numeric_limits<float>::lowest();
		for (const AfterAnItem& after : afterItems) {
			if (after.figure->anchorY <= last) {
				after.figure->anchorY = std::nextafter(last, std::numeric_limits<float>::infinity());
			}
			// Whoever stands by a chair is after the slice of its sitter keyed where he would be.
			while (std::ranges::binary_search(sliceKeys, after.figure->anchorY)) {
				after.figure->anchorY = std::nextafter(after.figure->anchorY, std::numeric_limits<float>::infinity());
			}
			last = after.figure->anchorY;
		}
		for (const Drawn& drawn : figures) {
			const auto found = held.find(drawn.entity);
			if (found == held.end() || found->second.mesh == nullptr) {
				continue;
			}
			const Held& mine = found->second;
			if (mine.mesh->carry.has_value()) {
				// Under the thing, the thing, over it: at one key, which the stream's sort keeps in this order.
				for (size_t index = 0; index < drawn.count; ++index) {
					assets::EntitySprite& record = records[drawn.record + index];
					if (index > 0 && index + 1 < drawn.count) {
						record = carriedSprite(mine, mine.carried[index - 1]);
						continue;
					}
					record.position = mine.position;
					record.figureMesh = mine.mesh.get();
					record.anchorY = mine.anchorY;
					record.figureSlice = index == 0 ? assets::EntitySprite::kUnderCarried : assets::EntitySprite::kOverCarried;
				}
				continue;
			}
			for (size_t index = 0; index < mine.carriedDrawn; ++index) {
				records[drawn.record + index] = carriedSprite(mine, mine.carried[index]);
			}
			for (size_t slice = 0; slice + mine.carriedDrawn < drawn.count; ++slice) {
				assets::EntitySprite& record = records[drawn.record + mine.carriedDrawn + slice];
				record.position = mine.position;
				record.figureMesh = mine.mesh.get();
				if (slice < mine.mesh->slices.size()) {
					record.anchorY = mine.sliceKeys[slice];
					record.figureSlice = static_cast<uint32_t>(slice);
				} else {
					record.anchorY = mine.anchorY;
					record.figureSlice = assets::EntitySprite::kWholeFigure;
				}
			}
		}
	}

	std::optional<FigureDrawing::Placed> FigureDrawing::placed(ecs::EntityID entity) const {
		const auto found = held.find(entity);
		if (found == held.end() || found->second.mesh == nullptr) {
			return std::nullopt;
		}
		const Held& mine = found->second;
		float		anchorY = mine.mesh->slices.empty() ? mine.anchorY : std::numeric_limits<float>::lowest();
		for (const assets::FigureSlice& slice : mine.mesh->slices) {
			anchorY = std::max(anchorY, drawnKey(mine, slice));
		}
		return Placed{
			.origin = frame.origin + mine.position,
			.position = mine.position,
			.anchorY = anchorY,
			.crown = mine.mesh->crown,
			.paintsPastOutline = mine.mesh->paintsPastOutline,
		};
	}

	FigureDrawing::Shape* FigureDrawing::shapeOf(ecs::EntityID entity) {
		const auto mine = held.find(entity);
		if (mine == held.end() || mine->second.mesh == nullptr) {
			return nullptr;
		}
		const FigureKey& key = mine->second.key;
		auto			 found = shapes.find(key);
		if (found == shapes.end()) {
			// The hulls are the reference level's whatever is drawn, so that level is built and nothing else.
			const std::optional<assets::FigureSeat>	   seat = seatOf(key);
			const std::optional<assets::FigureCarried> carried = carriedOf(key);
			assets::FigureMeshArgs					   args = meshArgs(key, mine->second.meshLook->drawn, clothOf(key), seat, carried);
			args.level = assets::referenceDetailLevel(key.figure->detailLevels);
			args.outlineHulls = true;
			assets::FigureMesh built = assets::buildFigureMesh(args);
			found = shapes
						.emplace(key, Shape{.hulls = std::move(built.outlineHulls), .slices = std::move(built.slices), .hullSlices = std::move(built.hullSlices)})
						.first;
		}
		found->second.usedFrame = frameIndex;
		return &found->second;
	}

	bool FigureDrawing::covers(ecs::EntityID entity, world::WorldPoint point) {
		const Shape* shape = shapeOf(entity);
		if (shape == nullptr) {
			return false;
		}
		const Held&		mine = held.find(entity)->second;
		const glm::vec2 local = world::offset(frame.origin, point) - mine.position;
		const auto		holds = [local](const std::vector<glm::vec2>& hull) {
			 bool left = false;
			 bool right = false;
			 for (size_t index = 0; index < hull.size(); ++index) {
				 const glm::vec2 edge = hull[(index + 1) % hull.size()] - hull[index];
				 const glm::vec2 toPoint = local - hull[index];
				 const float	 side = edge.x * toPoint.y - edge.y * toPoint.x;
				 left = left || side > 0.0F;
				 right = right || side < 0.0F;
			 }
			 return hull.size() >= 3 && !(left && right);
		};
		// What he carries is him to a click, where it is drawn.
		const glm::vec2 clicked = world::offset(frame.origin, point);
		for (size_t index = 0; index < mine.carriedDrawn; ++index) {
			const assets::EntitySprite		sprite = carriedSprite(mine, mine.carried[index]);
			const cedar::Rect&				bounds = mine.carried[index].bounds;
			const glm::vec2					within = assets::InstanceTransform(sprite.position, sprite.rotation, sprite.scale).toLocal(clicked);
			if (within.x >= bounds.x && within.x <= bounds.x + bounds.width && within.y >= bounds.y && within.y <= bounds.y + bounds.height) {
				return true;
			}
		}
		if (shape->slices.empty()) {
			return std::ranges::any_of(shape->hulls, holds);
		}
		// Seated in an item, the point is on him where the last of his slices drawn there is not under a strip of
		// the item drawn after it.
		std::optional<uint32_t> last;
		for (size_t hull = 0; hull < shape->hulls.size(); ++hull) {
			if (holds(shape->hulls[hull])) {
				last = std::max(last.value_or(0), shape->hullSlices[hull]);
			}
		}
		return last.has_value() && !seatDrawnOver(mine.key, shape->slices[*last], local);
	}

	const assets::AssetSilhouette* FigureDrawing::outlineOf(ecs::EntityID entity) {
		Shape* shape = shapeOf(entity);
		if (shape == nullptr) {
			return nullptr;
		}
		if (!shape->outline.has_value()) {
			std::vector<geometry::Ring> rings;
			rings.reserve(shape->hulls.size());
			for (const std::vector<glm::vec2>& hull : shape->hulls) {
				geometry::Ring& ring = rings.emplace_back();
				ring.reserve(hull.size());
				for (const glm::vec2 point : hull) {
					ring.push_back(geometry::quantize({point.x, point.y}));
				}
			}
			shape->outline = assets::silhouetteOfShapes(std::move(rings));
		}
		return &*shape->outline;
	}

	std::vector<FigureDrawing::OutlinePiece> FigureDrawing::slicedOutlineOf(ecs::EntityID entity) {
		std::vector<OutlinePiece>	   pieces;
		const assets::AssetSilhouette* whole = outlineOf(entity);
		Shape*						   shape = whole != nullptr ? shapeOf(entity) : nullptr;
		if (shape == nullptr || shape->slices.empty()) {
			return pieces;
		}
		if (!shape->sliceLines.has_value()) {
			std::vector<std::vector<glm::vec2>> rings;
			rings.reserve(whole->rings.size());
			for (const geometry::Ring& ring : whole->rings) {
				std::vector<glm::vec2>& points = rings.emplace_back();
				points.reserve(ring.size());
				for (const geometry::Vec2i64& millimetres : ring) {
					const cedar::Vec2 point = geometry::dequantize(millimetres);
					points.emplace_back(point.x, point.y);
				}
			}
			shape->sliceLines = assets::sliceOutline(rings, shape->hulls, shape->hullSlices, shape->slices.size());
		}
		const Held& mine = held.find(entity)->second;
		for (size_t slice = 0; slice < shape->slices.size(); ++slice) {
			if (!(*shape->sliceLines)[slice].empty()) {
				pieces.push_back({.anchorY = drawnKey(mine, shape->slices[slice]), .lines = (*shape->sliceLines)[slice]});
			}
		}
		std::ranges::stable_sort(pieces, {}, &OutlinePiece::anchorY);
		return pieces;
	}

	void FigureDrawing::endFrame() {
		std::erase_if(held, [this](const auto& entry) { return entry.second.frame != frameIndex; });
		std::erase_if(coverWaits, [this](const auto& entry) { return entry.second.asked + 1 < frameIndex; });
		if (cacheBytes > kCacheBytes) {
			// The least lately drawn go first, down to under the bound by a margin; what a figure holds stays its own.
			std::vector<std::pair<uint64_t, FigureKey>> idle;
			for (const auto& [key, cached] : cache) {
				if (cached.usedFrame != frameIndex) {
					idle.emplace_back(cached.usedFrame, key);
				}
			}
			std::ranges::sort(idle, [](const auto& first, const auto& second) { return first.first < second.first; });
			const size_t target = kCacheBytes - kCacheBytes / kTrimDivisor;
			for (const auto& [usedFrame, key] : idle) {
				if (cacheBytes <= target) {
					break;
				}
				const auto found = cache.find(key);
				cacheBytes -= found->second.bytes;
				cache.erase(found);
			}
		}
		// What a figure of this frame holds points at its look and at its mesh's, so only the others go.
		if (looks.size() > kLooksKept) {
			std::erase_if(looks, [this](const auto& entry) {
				return entry.second.usedFrame != frameIndex &&
					   std::ranges::none_of(held, [&](const auto& figure) { return figure.second.meshLook == &entry.second; });
			});
		}
		frameCounters.people = static_cast<uint32_t>(std::ranges::count_if(looks, [this](const auto& entry) { return entry.second.usedFrame == frameIndex; }));
		trimLeastUsed(shapes, kShapesKept);
		trimLeastUsed(cloths, kClothsKept);
		frameCounters.cachedCloths = static_cast<uint32_t>(cloths.size());
		frameCounters.cachedMeshes = static_cast<uint32_t>(cache.size());
		frameCounters.cachedBytes = cacheBytes;
	}

} // namespace worldview
