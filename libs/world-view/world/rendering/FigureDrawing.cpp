#include "FigureDrawing.h"

#include "world/rendering/PackagedLayout.h"
#include "world/rendering/PileLayout.h"
#include "world/rendering/TemplateBounds.h"

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/DetailLevels.h>
#include <assets/TurnQuanta.h>
#include <assets/figure/FigureSlices.h>
#include <assets/ViewConfig.h>
#include <assets/ViewProjection.h>
#include <assets/placement/WorldDepthSort.h>
#include <ecs/PlaceKey.h>
#include <ecs/Wearing.h>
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
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

namespace worldview {

	namespace {

		constexpr float kMovingSpeed = 0.05F; // m/s; slower is standing
		constexpr float kTurnRadiansPerSecond = 540.0F * std::numbers::pi_v<float> / 180.0F;
		constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
		// Trimming lets go of this share of the bound, so what is full is not trimmed every frame.
		constexpr size_t kTrimDivisor = 4;
		// Shapes kept before the least lately asked for are let go: a selected walker's cycle at the default zoom is
		// 16 of them a heading.
		constexpr size_t kShapesKept = 256;
		// A figure is in view while its origin is within this many of its heights of the ground the camera shows:
		// lying, a figure and the cloth over it reach a height from its origin, and standing it rises less up the screen.
		constexpr float kReachHeights = 1.5F;
		// This share of the ground the camera shows, on every side of it, is where a figure has a mesh built before it is
		// seen, and keeps the last it had: a pan crosses it in some frames, and a build takes one.
		constexpr float kAheadShare = 0.25F;
		// Cloths kept before the least lately worn are let go. A cloth is a few dozen shapes, and one let go while its
		// sleeper still lies off the screen costs a run of its script when the camera comes back to him, so the bound
		// is by count, far above a colony's beds, and not by time.
		constexpr size_t kClothsKept = 512;
		// Looks kept before those no figure of the frame has are let go. A look is a resolved body, a few kilobytes,
		// so this is far above a colony's people and only stops the table growing without end as they come and go.
		constexpr size_t kLooksKept = 256;

		// How far off a surface's reach a worker's hands may be for a frame: a pixel at the nearest zoom. Another agent
		// walking into him shoves him, a little every frame, and his reach changes with where he stands.
		constexpr int32_t kReachToleranceMillimeters = 5;

		/// Whether two keys' figures touch the world alike: whether they stand, sit, or lie, the bed or the chair they
		/// are in and how it is turned, what their hands rest on, and what fills their arms. A mesh is drawn for another
		/// pose only where they do.
		bool touchesAlike(const FigureKey& one, const FigureKey& other) {
			return one.clip->lying == other.clip->lying && one.clip->seated == other.clip->seated &&
				   one.restTopMillimeters == other.restTopMillimeters && one.restTurnRadians == other.restTurnRadians &&
				   one.handSurfaceMillimeters == other.handSurfaceMillimeters &&
				   std::abs(one.handForwardMillimeters - other.handForwardMillimeters) <= kReachToleranceMillimeters &&
				   one.seat == other.seat && one.seatTurnQuanta == other.seatTurnQuanta && one.seatAcrossMillimeters == other.seatAcrossMillimeters &&
				   one.seatAlongMillimeters == other.seatAlongMillimeters && one.carriedHalfWidthMillimeters == other.carriedHalfWidthMillimeters &&
				   one.carriedHalfDepthMillimeters == other.carriedHalfDepthMillimeters && one.carriedHalfHeightMillimeters == other.carriedHalfHeightMillimeters;
		}

		size_t meshBytes(const assets::FigureMesh& mesh) {
			return sizeof(assets::FigureMesh) + mesh.mesh.vertices.capacity() * sizeof(cedar::Vec2) + mesh.mesh.colors.capacity() * sizeof(cedar::Color) +
				   mesh.mesh.indices.capacity() * sizeof(uint16_t) + mesh.slices.capacity() * sizeof(assets::FigureSlice);
		}

		// How far before a body the near edge of what he has and does not hold in his arms is.
		constexpr float kSetDownClearMeters = 0.4F;

		// A pile lies flat across the arms: it is this share of its sprite's lesser side thick.
		constexpr float kPileThicknessShare = 0.3F;

		glm::vec2 turned(glm::vec2 point, float turn) {
			return {point.x * std::cos(turn) - point.y * std::sin(turn), point.x * std::sin(turn) + point.y * std::cos(turn)};
		}

		/// How far a box turned by `turn` reaches from its middle along the unit vector `along`.
		float reachAlong(const assets::FigureCarried& box, float turn, glm::vec2 along) {
			const glm::vec2 inBox = turned(along, -turn);
			return std::abs(inBox.x) * box.halfWidth + std::abs(inBox.y) * box.halfDepth;
		}

		// How many frames a turn a carried crate was drawn at keeps its layouts, and the most turns kept.
		constexpr uint64_t kCrateTurnKeepFrames = 600;
		constexpr size_t   kCrateTurnsKept = 96;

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
			for (const ecs::WornLooks::Garment& garment : person.worn->garments) {
				mix(std::hash<std::string>{}(garment.defName));
				mix(std::hash<std::string>{}(garment.material));
			}
		}
		return hash;
	}

	void FigureDrawing::beginFrame(const Frame& newFrame) {
		frame = newFrame;
		++frameIndex;
		figures.clear();
		frameCounters = {.meshBuildsTotal = meshBuilds, .posesTotal = posesAsked, .posesDrawnTotal = posesDrawn, .coverScriptRunsTotal = coverScriptRuns};
		// A cleared registry frees its figure defs, and a new def may stand where an old one did. A mesh is built under
		// the view config (the height ratio, the outline), so a change of it leaves every mesh and shape stale, and the
		// size of what is carried.
		const uint64_t generation = assets::AssetRegistry::Get().generation();
		const uint64_t revision = assets::GameViewConfig::Get().revision();
		if (generation != registryGeneration) {
			looks.clear();
			crateTurns.clear();
			refused.clear();
			coarsened.clear();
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
			failed.clear();
			held.clear();
			carriedLooks.clear();
			shapes.clear();
			builder.dropAll();
		}
		for (FigureBuilder::Finished& done : builder.takeFinished()) {
			if (const auto mine = held.find(done.job.figure); tookBuild(done) && mine != held.end()) {
				mine->second.arrived = {.key = done.job.build.key, .mesh = std::move(done.mesh), .look = std::move(done.job.look)};
			}
		}
	}

	const FigureDrawing::Look* FigureDrawing::lookOf(const ecs::World& world, ecs::EntityID entity, const assets::AssetDefinition& def, Held& mine) {
		const auto* body = world.getComponent<ecs::Body>(entity);
		const auto* inventory = world.getComponent<ecs::Inventory>(entity);
		// Nearly always who he was last frame in the same garments, which is told without reading how they look.
		if (mine.look != nullptr) {
			const Person& who = *mine.look->who;
			const bool	  sameBody = who.body.has_value() ? body != nullptr && *who.body == *body : body == nullptr;
			const bool	  sameWorn = who.worn.has_value() ? inventory != nullptr && ecs::wearsExactly(*inventory, mine.worn) : inventory == nullptr;
			if (who.figure == def.figure.get() && sameBody && sameWorn) {
				mine.look->usedFrame = frameIndex;
				return mine.look;
			}
		}
		mine.worn = inventory != nullptr ? ecs::wornItems(*inventory) : std::vector<ecs::EntityID>{};
		Person person{
			.figure = def.figure.get(),
			.body = body != nullptr ? std::optional<ecs::Body>(*body) : std::nullopt,
			.worn = inventory != nullptr ? std::optional<ecs::WornLooks>(ecs::wornLooks(world, *inventory)) : std::nullopt,
		};
		if (const auto found = looks.find(person); found != looks.end()) {
			found->second.usedFrame = frameIndex;
			return &found->second;
		}
		// Once a person, when his look is made, so a hair style the data no longer has is logged once.
		Look look{
			.drawn = std::make_shared<const assets::FigureLook>(personLook(def, body, person.worn.has_value() ? &*person.worn : nullptr)), .usedFrame = frameIndex
		};
		if (body != nullptr || person.worn.has_value()) {
			look.person = ++peopleNumbered;
		}
		if (!def.figure->skeleton.limbs.empty()) {
			look.legLength = look.drawn->body.boneLengths[assets::SkeletonDef::limbBone(0, 0)] + look.drawn->body.boneLengths[assets::SkeletonDef::limbBone(0, 1)];
		}
		look.lyingLength = look.drawn->body.boneLengths[assets::SkeletonDef::kSpineBone] + look.drawn->body.boneLengths[assets::SkeletonDef::kNeckBone];
		look.reach = kReachHeights * look.drawn->body.parameters.height;
		const auto kept = looks.emplace(std::move(person), std::move(look)).first;
		kept->second.who = &kept->first;
		return &kept->second;
	}

	std::shared_ptr<const assets::CoverCloth> FigureDrawing::clothOf(const FigureKey& key) {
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
		return found->second.cloth;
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
			 *key.figure, look.drawn->body, look.drawn->outfit, *key.clip, {.restTop = static_cast<float>(key.restTopMillimeters) / 1000.0F}
		 );
		assets::CoverScript& script = coverScripts.try_emplace(key.cover, *key.cover).first->second;
		assets::CoverSpread	 spread = script.spread(sleeper, key.seed);
		frameCounters.coverScriptMicroseconds +=
			static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count());
		++frameCounters.coverScriptRuns;
		frameCounters.coverScriptRunsTotal = ++coverScriptRuns;
		Spread kept{.cloth = nullptr, .usedFrame = frameIndex};
		if (spread.error.empty()) {
			kept.cloth = std::make_shared<const assets::CoverCloth>(std::move(spread.cloth));
		} else if (std::ranges::find(failedCovers, key.cover) == failedCovers.end()) {
			failedCovers.push_back(key.cover);
			LOG_ERROR(Engine, "A cover's script failed, so its sleeper has no cover: %s", spread.error.c_str());
		}
		coverWaits.erase(key);
		cloths.emplace(key, std::move(kept));
		return true;
	}

	FigureBuilder::Job FigureDrawing::jobFor(ecs::EntityID entity, const Held& mine) {
		return {.figure = entity, .build = figureBuild(mine.pose), .look = mine.look->drawn, .cloth = clothOf(mine.pose)};
	}

	bool FigureDrawing::tookBuild(const FigureBuilder::Finished& done) {
		const FigureKey& key = done.job.build.key;
		frameCounters.buildMicroseconds += done.microseconds;
		const std::pair<const assets::FigureDef*, uint32_t> whose{key.figure, key.person};
		if (done.mesh->error.empty()) {
			++frameCounters.meshesBuilt;
			frameCounters.meshBuildsTotal = ++meshBuilds;
			if (done.mesh->level != key.level && std::ranges::find(coarsened, whose) == coarsened.end()) {
				coarsened.push_back(whose);
				LOG_WARNING(
					Engine, "Person %u has more vertices than one mesh holds at %g pixels a metre (clip %s), so is drawn as at %g", key.person,
					key.figure->detailLevels[key.level], key.clip->name.c_str(), key.figure->detailLevels[done.mesh->level]
				);
			}
			return true;
		}
		failed.insert(failureOf(key));
		if (std::ranges::find(refused, whose) == refused.end()) {
			refused.push_back(whose);
			LOG_ERROR(Engine, "A figure's mesh was not built (person %u, clip %s): %s", key.person, key.clip->name.c_str(), done.mesh->error.c_str());
		}
		return false;
	}

	void FigureDrawing::draw(Held& mine, Built mesh) {
		mine.drawn = std::move(mesh);
		if (mine.inView) {
			frameCounters.posesDrawnTotal = ++posesDrawn;
		}
	}

	void FigureDrawing::add(ecs::World& world, ecs::EntityID entity, const assets::AssetDefinition& def, const ecs::CreaturePose& pose) {
		const auto* location = world.getComponent<ecs::Location>(entity);
		if (def.figure == nullptr || location == nullptr) {
			return;
		}
		Held&					 mine = held[entity];
		const Look*				 look = lookOf(world, entity, def, mine);
		const assets::FigureDef& figure = *look->drawn->figure;

		// The clip: the walk while it moves, else the clip of what it is doing, else standing (section 5.1).
		float speed = 0.0F;
		if (const auto* velocity = world.getComponent<ecs::Velocity>(entity)) {
			speed = glm::length(velocity->value);
		}
		// A mood may have a walk of its own.
		const auto*				  stance = world.getComponent<ecs::Posture>(entity);
		const assets::PostureDef* posture = stance != nullptr && !stance->name.empty() ? figure.posture(stance->name) : nullptr;
		const std::string_view	  walk = posture != nullptr && !posture->walk.empty() ? std::string_view(posture->walk) : std::string_view("walk");
		const assets::ClipDef*	  clip = speed > kMovingSpeed ? figure.clip(walk) : !pose.motion.empty() ? figure.clip(pose.motion) : nullptr;
		if (clip == nullptr) {
			clip = figure.clip("stand");
		}
		// With both arms full he walks and stands holding it, whatever else he is doing on his feet. Seated he
		// has no arms for it: it is drawn on the ground before him (finish). A sleeper has put it down.
		// What he carries is read only for a figure near the view, as far as one is built for.
		mine.ground = frame.view.meters(pose.point.value_or(location->point));
		const auto within = [&](float reach) {
			return mine.ground.x + reach >= frame.visibleLow.x && mine.ground.x - reach <= frame.visibleHigh.x && mine.ground.y + reach >= frame.visibleLow.y &&
				   mine.ground.y - reach <= frame.visibleHigh.y;
		};
		const glm::vec2 shown = frame.visibleHigh - frame.visibleLow;
		mine.inView = within(look->reach);
		const bool near = mine.inView || within(look->reach + kAheadShare * std::max(shown.x, shown.y));
		if (near) {
			readCarried(world, entity, mine);
		} else {
			mine.carried.reset();
			mine.carriedRead = false;
			mine.carriedTurnKnown = false;
		}
		const CarriedLook* carried = mine.carried.get();
		if (carried != nullptr && !clip->lying && !clip->seated) {
			const assets::ClipDef* holding = figure.clip(speed > kMovingSpeed ? "carry" : "hold");
			if (holding != nullptr && holding->hands == assets::ClipHands::Holding) {
				clip = holding;
			} else {
				carried = nullptr;
				if (carriedUnheldLogged.insert(def.defName).second) {
					LOG_WARNING(Engine, "The figure '%s' has no carry and hold clips: what it carries is drawn on the ground by it", def.defName.c_str());
				}
			}
		} else {
			carried = nullptr;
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
			// From one walk to another his feet go on from where they are.
			if (before == nullptr || !(before->stride > 0.0F && clip->stride > 0.0F)) {
				animation.phase = 0.0F;
			}
			animation.clip = clip->name;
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
		if (clip->lying) {
			posture = nullptr;
		}

		// His heading eases on the ground, and he is drawn at what it is on the screen, so the view's turning turns him at once.
		const StandingView seen = frame.view.at(pose.point.value_or(location->point));
		const float	  seenTurn = seen.heading(*animation.turnRadians);
		const uint8_t level = assets::detailLevelFor(figure.detailLevels, frame.pixelsPerMeter);
		const float	  density = figure.detailLevels[level];
		const bool	  pinned = clip->hands == assets::ClipHands::Pinned && pose.handSurfaceMeters.has_value();
		const bool	  resting = clip->lying && pose.restsOn.has_value();
		// Lying on an item or seated in it he is laid as it is: where it has him, for the turn in quanta it is laid for, and
		// drawn turned by the rest of its turn with it. So his mesh is his until the item's own view is another.
		const assets::AssetDefinition* seat = clip->seated && pose.restsOn.has_value() ? assets::AssetRegistry::Get().getDefinitionById(pose.restsOn->defNameId) : nullptr;
		const bool			 onItem = resting || seat != nullptr;
		uint32_t			 itemTurnQuanta = 0;
		glm::vec2			 seatFromFigure{0.0F};
		std::optional<float> restTurn;
		mine.itemRest = 0.0F;
		if (onItem) {
			const StandingView itemSeen = frame.view.at(pose.restsOn->position);
			itemTurnQuanta = itemSeen.itemTurnOf(pose.restsOn->turnRadians);
			mine.itemRest = itemSeen.itemRest();
			const float fromGround = assets::turnRadiansFromQuanta(itemTurnQuanta) - pose.restsOn->turnRadians;
			restTurn = ecs::easedTurn(wantedTurn + fromGround, wantedTurn + fromGround, 0.0F);
			if (seat != nullptr) {
				seatFromFigure = -turned(world::offset(pose.restsOn->position, pose.point.value_or(location->point)), fromGround);
			}
		}
		const int32_t	restTopMillimeters = onItem ? keyMillimeters(pose.restsOn->topMeters) : 0;
		const assets::UseCover* cover = resting ? pose.restsOn->cover : nullptr;
		// Who he is, where he lies, and which time this is: the same every frame he lies there, and whenever his
		// cloth is spread again, and not the next sleeper's or his own the next night.
		uint32_t coverSeed = 0;
		if (cover != nullptr) {
			const std::uint64_t place = std::hash<ecs::PlaceKey>{}(ecs::placeKey(pose.restsOn->position, pose.restsOn->defNameId));
			coverSeed = foundation::hash3(
				static_cast<int32_t>(static_cast<uint32_t>(entity)), static_cast<int32_t>(static_cast<uint32_t>(place)),
				static_cast<int32_t>(static_cast<uint32_t>(place >> 32U)), 0x5EEDC10FU + animation.timesLain * 0x9E3779B9U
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
			.phaseStep = holdsOnePose(*clip) ? uint16_t{0} : figureStep(animation.phase, figurePhaseSteps(density)),
			.turnStep = onItem ? uint16_t{0} : figureStep(seenTurn / kFullTurn, figureTurnSteps(density)),
			.restTopMillimeters = restTopMillimeters,
			.handSurfaceMillimeters = pinned ? keyMillimeters(*pose.handSurfaceMeters) : FigureKey::kNoHandSurface,
			.handForwardMillimeters = pinned ? keyMillimeters(pose.handForwardMeters) : 0,
			.restTurnRadians = restTurn,
			.cover = cover,
			.coverSeed = coverSeed,
			.seat = seat,
			.seatTurnQuanta = seat != nullptr ? itemTurnQuanta : 0,
			.seatAcrossMillimeters = keyMillimeters(seatFromFigure.x),
			.seatAlongMillimeters = keyMillimeters(seatFromFigure.y),
			.level = level,
			.carriedHalfWidthMillimeters = carried != nullptr ? std::max(1, keyMillimeters(carried->box.halfWidth)) : 0,
			.carriedHalfDepthMillimeters = carried != nullptr ? keyMillimeters(carried->box.halfDepth) : 0,
			.carriedHalfHeightMillimeters = carried != nullptr ? keyMillimeters(carried->box.halfHeight) : 0,
		};

		mine.frame = frameIndex;
		mine.look = look;
		mine.atPosePoint = pose.point.has_value();
		mine.restingKey = restingDrawKey(pose, frame.view);
		mine.turn = figureTurn(key) + mine.itemRest;
		mine.carriedInArms = false;
		mine.carriedRecords = 0;
		if (!mine.carriedTurnKnown) {
			mine.carriedTurn = mine.turn;
			mine.carriedTurnKnown = true;
		}
		if (seat != nullptr) {
			mine.seatY = frame.view.meters(pose.restsOn->position).y;
		}
		if (mine.inView && mine.pose != key) {
			frameCounters.posesTotal = ++posesAsked;
		}
		mine.pose = key;
		mine.needed = false;
		figures.emplace_back(entity, &mine);

		if (Built arrived = std::exchange(mine.arrived, {}); arrived.mesh != nullptr && near && mine.drawn.key != key && touchesAlike(arrived.key, key)) {
			draw(mine, std::move(arrived));
		}
		const bool holds = mine.drawn.mesh != nullptr && touchesAlike(mine.drawn.key, key);
		if (!near) {
			mine.drawn = {};
			builder.drop(entity);
		} else if ((holds && mine.drawn.key == key) || failed.contains(failureOf(key))) {
			// A mesh that cannot be built leaves him the one he holds.
			builder.drop(entity);
		} else if (!mine.inView) {
			// One to come into view with is enough: his steps are not followed until he does.
			if (!holds) {
				builder.ask(jobFor(entity, mine));
			}
		} else if (holds) {
			builder.ask(jobFor(entity, mine));
			++frameCounters.meshesBehind;
		} else {
			builder.drop(entity);
			mine.needed = true;
		}
	}

	void FigureDrawing::buildNeeded() {
		std::vector<FigureBuilder::Job> jobs;
		for (const auto& [entity, mine] : figures) {
			if (mine->needed) {
				jobs.push_back(jobFor(entity, *mine));
			}
		}
		if (jobs.empty()) {
			return;
		}
		const auto began = std::chrono::steady_clock::now();
		for (FigureBuilder::Finished& done : builder.buildNow(std::move(jobs))) {
			if (tookBuild(done)) {
				++frameCounters.meshesWaited;
				draw(held.find(done.job.figure)->second, {.key = done.job.build.key, .mesh = std::move(done.mesh), .look = std::move(done.job.look)});
			}
		}
		frameCounters.waitMicroseconds =
			static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count());
	}

	float FigureDrawing::sliceKey(const Held& mine, const assets::FigureSlice& slice) {
		return figureSliceKey(slice, mine.seatY, mine.position.y);
	}

	float FigureDrawing::drawnKey(const Held& mine, const assets::FigureSlice& slice) {
		const auto same = std::ranges::find_if(mine.drawn.mesh->slices, [&](const assets::FigureSlice& drawn) { return drawn.sameKey(slice); });
		const auto index = static_cast<size_t>(same - mine.drawn.mesh->slices.begin());
		return index < mine.sliceKeys.size() ? mine.sliceKeys[index] : sliceKey(mine, slice);
	}

	void FigureDrawing::readCarried(ecs::World& world, ecs::EntityID entity, Held& mine) {
		const auto* inventory = world.getComponent<ecs::Inventory>(entity);
		const bool	crate = inventory != nullptr && inventory->carryingPackagedEntity.has_value();
		const bool	armful = !crate && inventory != nullptr && inventory->leftHand.has_value() && inventory->rightHand.has_value() &&
							inventory->leftHand->defName == inventory->rightHand->defName;
		if (!crate && !armful) {
			mine.carried.reset();
			mine.carriedRead = false;
			mine.carriedTurnKnown = false;
			return;
		}
		// What his hands held last frame was looked up then: the registry is asked only when they change.
		const uint64_t		package = crate ? *inventory->carryingPackagedEntity + 1 : 0;
		const ecs::EntityID uniqueItem = crate ? ecs::kInvalidEntity : inventory->leftHand->uniqueItem;
		const uint32_t quantity = crate ? 0 : inventory->leftHand->quantity;
		const auto*	   packaged = crate ? world.getComponent<ecs::Appearance>(*inventory->carryingPackagedEntity) : nullptr;
		if (crate && packaged == nullptr) {
			mine.carried.reset();
			mine.carriedRead = false;
			mine.carriedTurnKnown = false;
			return;
		}
		const std::string& defName = crate ? packaged->defName : inventory->leftHand->defName;
		if (mine.carriedRead && mine.carriedPackage == package && mine.carriedItem == uniqueItem && mine.carriedQuantity == quantity && mine.carriedDef == defName) {
			return;
		}
		if (!mine.carriedRead || mine.carriedPackage != package || mine.carriedDef != defName) {
			mine.carriedTurnKnown = false;
		}
		mine.carriedRead = true;
		mine.carriedPackage = package;
		mine.carriedItem = uniqueItem;
		mine.carriedQuantity = quantity;
		mine.carriedDef = defName;
		if (crate) {
			mine.carried = crateLook(defName);
			return;
		}
		mine.carried = ecs::itemIsTwoHand(assets::AssetRegistry::Get(), defName) ? pileLook(world, defName, uniqueItem, quantity) : nullptr;
	}

	std::shared_ptr<const FigureDrawing::CarriedLook> FigureDrawing::crateLook(const std::string& itemDefName) {
		const CratedItem& crated = cratedItem(itemDefName);
		if (crated.crateTemplate == 0) {
			return nullptr;
		}
		const auto [found, added] = carriedLooks.try_emplace((uint64_t{1} << 63) | crated.itemTemplate);
		if (added) {
			auto look = std::make_shared<CarriedLook>();
			look->crate = crated;
			look->box = crateBox(crated);
			found->second = std::move(look);
		}
		return found->second;
	}

	std::shared_ptr<const FigureDrawing::CarriedLook> FigureDrawing::pileLook(const ecs::World& world, const std::string& defName, ecs::EntityID uniqueItem, uint32_t quantity) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const uint32_t		   templateId = looseItem(world, defName, {}, uniqueItem).templateId;
		const PileItem		   item = pileItem(registry.getDefinition(defName));
		// A pile's look is its sprites, and every quantity that makes as many sprites makes the same ones.
		const auto [found, added] = carriedLooks.try_emplace((static_cast<uint64_t>(pileSpriteCount(quantity, item.stackSize)) << 32) | templateId);
		if (!added) {
			return found->second;
		}
		const cedar::Rect bounds = templateBounds(registry.getTemplate(templateId));
		if (bounds.width <= 0.0F || bounds.height <= 0.0F) {
			return nullptr;
		}
		const PileLayout pile = pileLayout({0.0F, 0.0F}, defName, {.templateId = templateId}, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}, bounds, item, quantity);
		glm::vec2		 low{std::numeric_limits<float>::max()};
		glm::vec2		 high{std::numeric_limits<float>::lowest()};
		for (size_t index = 0; index < pile.count; ++index) {
			low = glm::min(low, pile.sprites[index].position + glm::vec2{bounds.x, bounds.y});
			high = glm::max(high, pile.sprites[index].position + glm::vec2{bounds.x + bounds.width, bounds.y + bounds.height});
		}
		auto			look = std::make_shared<CarriedLook>();
		const glm::vec2 middle = (low + high) / 2.0F;
		for (size_t index = 0; index < pile.count; ++index) {
			const assets::EntitySprite& sprite = pile.sprites[index];
			look->pieces.push_back({
				.templateId = sprite.templateId,
				.offset = sprite.position - middle,
				.scale = sprite.scale,
				.colorTint = sprite.colorTint,
				.keyOffset = sprite.anchorY - sprite.position.y,
				.bounds = bounds,
			});
		}
		look->box = {
			.halfWidth = (high.x - low.x) / 2.0F,
			.halfDepth = (high.y - low.y) / 2.0F,
			.halfHeight = kPileThicknessShare * std::min(bounds.width, bounds.height),
		};
		found->second = std::move(look);
		return found->second;
	}

	size_t FigureDrawing::carriedPieces(const CarriedLook& carried, float turn) {
		return carried.crate.has_value() ? cratedRecordCount(*carried.crate, assets::turnQuantaFromRadians(turn)) : carried.pieces.size();
	}

	glm::vec2 FigureDrawing::carriedGround(const Held& mine) {
		const assets::FigureCarried& box = mine.carried->box;
		if (mine.carriedInArms) {
			return mine.position + carriedGroundFromFigure(*mine.drawn.mesh->carry, box);
		}
		const glm::vec2 ahead{-std::sin(mine.turn), std::cos(mine.turn)};
		// On his feet or seated with no arms for it: on the ground before him.
		return mine.ground + ahead * (kSetDownClearMeters + reachAlong(box, mine.carriedTurn, ahead));
	}

	void FigureDrawing::writeCarried(const Held& mine, std::span<assets::EntitySprite> into) {
		const CarriedLook& carried = *mine.carried;
		const glm::vec2	   ground = carriedGround(mine);
		if (carried.crate.has_value()) {
			// The crate's and the item's layouts at his turn are asked for each frame and read in that frame only: the
			// registry lets go of one nothing asked for, with no change of its generation. In his arms every record is
			// at his key, in the order they stand in, which the stream's sort keeps.
			const uint32_t					  turnQuanta = assets::turnQuantaFromRadians(mine.carriedTurn);
			std::vector<assets::EntitySprite> drawn;
			cratedRecords(*carried.crate, ground, turnQuanta, drawn, nullptr);
			for (size_t index = 0; index < into.size(); ++index) {
				into[index] = index < drawn.size() ? drawn[index] : assets::EntitySprite{};
				if (mine.carriedInArms) {
					into[index].anchorY = mine.anchorY;
				}
			}
			const auto same = std::ranges::find_if(crateTurns, [&](const CrateTurn& kept) {
				return kept.crateTemplate == carried.crate->crateTemplate && kept.itemTemplate == carried.crate->itemTemplate && kept.turnQuanta == turnQuanta;
			});
			if (same != crateTurns.end()) {
				same->frame = frameIndex;
			} else {
				crateTurns.push_back({carried.crate->crateTemplate, carried.crate->itemTemplate, turnQuanta, frameIndex});
			}
			return;
		}
		for (size_t index = 0; index < into.size(); ++index) {
			const CarriedPiece&	  piece = carried.pieces[index];
			assets::EntitySprite& record = into[index];
			record = {};
			record.templateId = piece.templateId;
			record.position = ground + turned(piece.offset, mine.carriedTurn);
			record.rotation = mine.carriedTurn;
			record.scale = piece.scale;
			record.colorTint = piece.colorTint;
			record.anchorY = mine.carriedInArms ? mine.anchorY : record.position.y + piece.keyOffset;
		}
	}

	void FigureDrawing::place(Held& mine) const {
		const FigureKey& drawn = mine.drawn.key;
		const bool		 lying = drawn.clip->lying;
		mine.position = mine.ground;
		mine.rotation = drawn.restTurnRadians.has_value() ? mine.itemRest : 0.0F;
		if (lying && !mine.atPosePoint) {
			// The mesh of a lying figure is about its head; asleep where he stood, his hips stay where he stood.
			const float turn = figureTurn(drawn) + mine.rotation;
			mine.position -= glm::vec2{-std::sin(turn), std::cos(turn)} * mine.look->lyingLength;
		}
		mine.anchorY = mine.restingKey.value_or(assets::figureAnchorY(mine.position.y, lying, mine.drawn.mesh->frontGroundY));
		mine.standing = !lying && !mine.restingKey.has_value();
	}

	void FigureDrawing::finish(std::vector<assets::EntitySprite>& records, std::span<const assets::GroundSpan> spans) {
		for (const auto& [entity, mine] : figures) {
			if (mine->drawn.mesh == nullptr) {
				mine->position = mine->ground;
				continue;
			}
			place(*mine);
			// He has a thing in his arms only in a mesh cut for its box: one whose own could not be built has no place for
			// it, and it is drawn on the ground by him.
			mine->carriedInArms = mine->drawn.mesh->carry.has_value() && mine->pose.carriedHalfWidthMillimeters != 0 && touchesAlike(mine->drawn.key, mine->pose);
			if (mine->carriedInArms) {
				mine->carriedTurn = figureTurn(mine->drawn.key);
				mine->carriedRecords = carriedPieces(*mine->carried, mine->carriedTurn);
			}
		}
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
		for (const auto& [entity, figure] : figures) {
			Held& mine = *figure;
			if (mine.drawn.mesh == nullptr) {
				continue;
			}
			frameCounters.orderLoops += static_cast<uint32_t>(mine.drawn.mesh->orderLoops);
			mine.sliceKeys.assign(mine.drawn.mesh->slices.size(), 0.0F);
			if (!mine.drawn.mesh->slices.empty()) {
				for (size_t slice = 0; slice < mine.drawn.mesh->slices.size(); ++slice) {
					slicesAt.push_back({.key = sliceKey(mine, mine.drawn.mesh->slices[slice]), .entity = entity, .figure = &mine, .slice = slice});
				}
				continue;
			}
			if (mine.standing) {
				mine.anchorY = assets::figureKeyBeside(mine.position.y, mine.position.x + mine.drawn.mesh->minX, mine.position.x + mine.drawn.mesh->maxX, spans);
			}
			if (mine.restingKey.has_value() || (mine.standing && mine.anchorY != mine.position.y)) {
				afterItems.push_back({&mine, entity});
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
		for (const auto& [entity, figure] : figures) {
			const Held& mine = *figure;
			if (mine.drawn.mesh == nullptr) {
				continue;
			}
			const auto append = [&](uint32_t slice, float anchorY) {
				assets::EntitySprite& record = records.emplace_back();
				record.position = mine.position;
				record.rotation = mine.rotation;
				record.anchorY = anchorY;
				record.figureMesh = mine.drawn.mesh.get();
				record.figureSlice = slice;
			};
			if (mine.carriedInArms) {
				// Under the thing, the thing, over it: at one key, which the stream's sort keeps in this order.
				append(assets::EntitySprite::kUnderCarried, mine.anchorY);
				const size_t first = records.size();
				records.resize(first + mine.carriedRecords);
				writeCarried(mine, std::span(records).subspan(first));
				append(assets::EntitySprite::kOverCarried, mine.anchorY);
			} else if (mine.drawn.mesh->slices.empty()) {
				append(assets::EntitySprite::kWholeFigure, mine.anchorY);
			}
			for (size_t slice = 0; slice < mine.sliceKeys.size(); ++slice) {
				append(static_cast<uint32_t>(slice), mine.sliceKeys[slice]);
			}
		}
		// What a figure in view has and does not hold in his arms is never left undrawn: it stands on the ground
		// before him, keyed where it stands, as a thing of its own. Seated he has no arms
		// for it; on his feet it is a figure with no carry and hold clips, or a mesh that could not be built.
		// In the order of their ids, so two things at one key are drawn in the same order every frame.
		std::vector<ecs::EntityID> setDown;
		for (const auto& [entity, mine] : held) {
			if (mine.frame == frameIndex && mine.inView && mine.carried != nullptr && !mine.carriedInArms) {
				setDown.push_back(entity);
			}
		}
		std::ranges::sort(setDown);
		for (const ecs::EntityID entity : setDown) {
			Held& mine = held.find(entity)->second;
			mine.carriedRecords = carriedPieces(*mine.carried, mine.carriedTurn);
			const size_t first = records.size();
			records.resize(first + mine.carriedRecords);
			writeCarried(mine, std::span(records).subspan(first));
		}
	}

	std::optional<FigureDrawing::Placed> FigureDrawing::placed(ecs::EntityID entity) const {
		const auto found = held.find(entity);
		if (found == held.end() || found->second.drawn.mesh == nullptr) {
			return std::nullopt;
		}
		const Held& mine = found->second;
		float		anchorY = mine.drawn.mesh->slices.empty() ? mine.anchorY : std::numeric_limits<float>::lowest();
		for (const assets::FigureSlice& slice : mine.drawn.mesh->slices) {
			anchorY = std::max(anchorY, drawnKey(mine, slice));
		}
		std::optional<HeadEnd> lyingHead;
		if (mine.drawn.key.clip->lying) {
			// The origin is the ground under the head; what he lies on lifts the head up the screen from it.
			const assets::FigurePose pose = figurePose(figureBuild(mine.drawn.key), *mine.drawn.look);
			const glm::vec2			 centre = assets::projectToView(
				 pose.joints[assets::kHeadJoint], assets::viewProjection(mine.drawn.key.viewpoint, assets::GameViewConfig::Get().config())
			 );
			// The head is from the hips the way opposite to the way he faces.
			const float		turn = figureTurn(mine.drawn.key);
			const glm::vec2 headward{std::sin(turn), -std::cos(turn)};
			float			reach = std::numeric_limits<float>::lowest();
			for (const cedar::Vec2& vertex : mine.drawn.mesh->mesh.vertices) {
				reach = std::max(reach, glm::dot(glm::vec2{vertex.x, vertex.y} - centre, headward));
			}
			lyingHead = HeadEnd{.point = turned(centre + headward * reach, mine.rotation), .away = turned(headward, mine.rotation)};
		}
		return Placed{
			.origin = frame.view.point(mine.position),
			.position = mine.position,
			.rotation = mine.rotation,
			.anchorY = anchorY,
			.crown = turned(mine.drawn.mesh->crown, mine.rotation),
			.paintsPastOutline = mine.drawn.mesh->paintsPastOutline,
			.lyingHead = lyingHead,
		};
	}

	FigureDrawing::Shape* FigureDrawing::shapeOf(ecs::EntityID entity) {
		const auto mine = held.find(entity);
		if (mine == held.end() || mine->second.drawn.mesh == nullptr) {
			return nullptr;
		}
		const FigureKey& key = mine->second.drawn.key;
		auto			 found = shapes.find(key);
		if (found == shapes.end()) {
			// The hulls are the reference level's whatever is drawn, so that level is built and nothing else.
			assets::FigureMesh built = buildFigureOutline(figureBuild(key), *mine->second.drawn.look, clothOf(key).get());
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
		const glm::vec2 local = turned(frame.view.meters(point) - mine.position, -mine.rotation);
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
		if (mine.carried != nullptr && mine.carriedRecords > 0) {
			const glm::vec2 fromThing = frame.view.meters(point) - carriedGround(mine);
			if (mine.carried->crate.has_value()) {
				if (cratedUnder(*mine.carried->crate, {0.0F, 0.0F}, assets::turnQuantaFromRadians(mine.carriedTurn), fromThing)) {
					return true;
				}
			} else {
				for (const CarriedPiece& piece : mine.carried->pieces) {
					const glm::vec2 within = assets::InstanceTransform(turned(piece.offset, mine.carriedTurn), mine.carriedTurn, piece.scale).toLocal(fromThing);
					if (within.x >= piece.bounds.x && within.x <= piece.bounds.x + piece.bounds.width && within.y >= piece.bounds.y &&
						within.y <= piece.bounds.y + piece.bounds.height) {
						return true;
					}
				}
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
		return last.has_value() && !seatDrawnOver(mine.drawn.key, shape->slices[*last], local);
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
		figures.clear();
		std::erase_if(held, [this](const auto& entry) {
			if (entry.second.frame == frameIndex) {
				return false;
			}
			builder.drop(entry.first);
			return true;
		});
		// A carrier walking a curve comes back through the turns he left: their layouts are asked for while they are
		// in recent use, so the registry does not work them out again nor the renderer build their views again.
		if (crateTurns.size() > kCrateTurnsKept) {
			std::ranges::sort(crateTurns, [](const CrateTurn& one, const CrateTurn& other) { return one.frame > other.frame; });
			crateTurns.resize(kCrateTurnsKept);
		}
		std::erase_if(crateTurns, [this](const CrateTurn& kept) { return frameIndex - kept.frame > kCrateTurnKeepFrames; });
		for (const CrateTurn& kept : crateTurns) {
			for (const uint32_t templateId : {kept.crateTemplate, kept.itemTemplate}) {
				if (templateId != 0 && kept.frame != frameIndex) {
					(void)assets::AssetRegistry::Get().stripLayout(templateId, kept.turnQuanta);
				}
			}
		}
		std::erase_if(coverWaits, [this](const auto& entry) { return entry.second.asked + 1 < frameIndex; });
		if (looks.size() > kLooksKept) {
			std::erase_if(looks, [this](const auto& entry) { return entry.second.usedFrame != frameIndex; });
		}
		frameCounters.people = static_cast<uint32_t>(std::ranges::count_if(looks, [this](const auto& entry) { return entry.second.usedFrame == frameIndex; }));
		trimLeastUsed(shapes, kShapesKept);
		trimLeastUsed(cloths, kClothsKept);
		frameCounters.cachedCloths = static_cast<uint32_t>(cloths.size());
		for (const auto& [entity, mine] : held) {
			if (mine.drawn.mesh != nullptr) {
				++frameCounters.heldMeshes;
				frameCounters.heldBytes += meshBytes(*mine.drawn.mesh);
			}
		}
	}

} // namespace worldview
