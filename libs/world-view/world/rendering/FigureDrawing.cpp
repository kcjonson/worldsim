#include "FigureDrawing.h"

#include "world/rendering/TemplateBounds.h"

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <assets/placement/WorldDepthSort.h>
#include <ecs/World.h>
#include <ecs/components/AnimationState.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Transform.h>
#include <cedar/utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <numbers>

namespace worldview {

	namespace {

		constexpr float kMovingSpeed = 0.05F; // m/s; slower is standing
		constexpr float kTurnRadiansPerSecond = 540.0F * std::numbers::pi_v<float> / 180.0F;
		constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
		// Steps a pixel a metre of the level's density. A foot's swing moves two pixels a step at the level's own
		// density and a shoulder's arc under one; a turn is eased nine degrees a frame, so a finer turn step is never
		// seen in one. Few enough that a level's whole walk (every phase at every turn) is kept at the default zoom.
		constexpr float	   kPhaseStepsPerDensity = 2.0F / 3.0F;
		constexpr float	   kTurnStepsPerDensity = 4.0F / 3.0F;
		constexpr uint32_t kLeastPhaseSteps = 8;
		constexpr uint32_t kMostPhaseSteps = 64;
		constexpr uint32_t kLeastTurnSteps = 16;
		constexpr uint32_t kMostTurnSteps = 128;
		// Trimming lets go of this share of the bound, so a full cache is not trimmed every frame.
		constexpr size_t kTrimDivisor = 4;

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

		size_t bytesOf(const assets::FigureMesh& mesh) {
			size_t bytes = sizeof(assets::FigureMesh) + mesh.mesh.vertices.capacity() * sizeof(mesh.mesh.vertices[0]) +
						   mesh.mesh.colors.capacity() * sizeof(mesh.mesh.colors[0]) + mesh.mesh.indices.capacity() * sizeof(mesh.mesh.indices[0]);
			for (const std::vector<glm::vec2>& hull : mesh.outlineHulls) {
				bytes += hull.capacity() * sizeof(glm::vec2);
			}
			return bytes;
		}

	} // namespace

	uint16_t figurePhaseSteps(float levelPixelsPerMeter) {
		return steps(kPhaseStepsPerDensity, levelPixelsPerMeter, kLeastPhaseSteps, kMostPhaseSteps);
	}

	uint16_t figureTurnSteps(float levelPixelsPerMeter) {
		return steps(kTurnStepsPerDensity, levelPixelsPerMeter, kLeastTurnSteps, kMostTurnSteps);
	}

	size_t FigureKeyHash::operator()(const FigureKey& key) const {
		size_t	   hash = std::hash<const void*>{}(key.figure);
		const auto mix = [&hash](size_t value) { hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2); };
		mix(std::hash<const void*>{}(key.clip));
		mix((static_cast<size_t>(key.phaseStep) << 24) | (static_cast<size_t>(key.turnStep) << 8) | key.level);
		mix(static_cast<size_t>(static_cast<uint32_t>(key.restTopMillimeters)));
		mix(static_cast<size_t>(static_cast<uint32_t>(key.handSurfaceMillimeters)));
		mix(static_cast<size_t>(static_cast<uint32_t>(key.handForwardMillimeters)));
		return hash;
	}

	void FigureDrawing::beginFrame(const Frame& newFrame) {
		frame = newFrame;
		++frameIndex;
		frameCounters = {};
		// A cleared registry frees its figure defs, and a new def may stand where an old one did.
		if (const uint64_t generation = assets::AssetRegistry::Get().generation(); generation != registryGeneration) {
			registryGeneration = generation;
			looks.clear();
			cache.clear();
			held.clear();
			refused.clear();
			cacheBytes = 0;
		}
	}

	const FigureDrawing::Look* FigureDrawing::lookOf(const assets::AssetDefinition& def) {
		if (const auto found = looks.find(def.figure.get()); found != looks.end()) {
			return &found->second;
		}
		const assets::FigureDef& figure = *def.figure;
		Look					 look{.figure = def.figure, .body = assets::resolveBody(figure, figure.body.base)};
		// Until a colonist has an outfit of his own he wears his def's first.
		if (!figure.outfits.empty()) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			for (const assets::OutfitWearDef& wear : figure.outfits.front().wears) {
				const assets::AssetDefinition* garment = registry.getDefinition(wear.garment);
				if (garment == nullptr || garment->garment == nullptr) {
					continue; // reported when the defs loaded (checkFigureReferences)
				}
				look.garments.push_back(garment->garment);
				look.outfit.push_back(assets::wornGarment(*garment->garment, wear));
			}
		}
		if (!figure.skeleton.limbs.empty()) {
			look.legLength = look.body.boneLengths[assets::SkeletonDef::limbBone(0, 0)] + look.body.boneLengths[assets::SkeletonDef::limbBone(0, 1)];
		}
		look.lyingLength = look.body.boneLengths[assets::SkeletonDef::kSpineBone] + look.body.boneLengths[assets::SkeletonDef::kNeckBone];
		return &looks.emplace(def.figure.get(), std::move(look)).first->second;
	}

	std::shared_ptr<const assets::FigureMesh> FigureDrawing::meshAt(const FigureKey& key, const Look& look) {
		if (const auto found = cache.find(key); found != cache.end()) {
			found->second.usedFrame = frameIndex;
			return found->second.mesh;
		}
		const float	 density = key.figure->detailLevels[key.level];
		const auto	 began = std::chrono::steady_clock::now();
		auto		 built = std::make_shared<assets::FigureMesh>(assets::buildFigureMesh({
			.figure = *key.figure,
			.body = look.body,
			.outfit = look.outfit,
			.clip = *key.clip,
			.phase = static_cast<float>(key.phaseStep) / static_cast<float>(figurePhaseSteps(density)),
			.turnRadians = static_cast<float>(key.turnStep) * kFullTurn / static_cast<float>(figureTurnSteps(density)),
			.pins =
				{
					.restTop = static_cast<float>(key.restTopMillimeters) / 1000.0F,
					.handSurface = key.handSurfaceMillimeters == FigureKey::kNoHandSurface
									   ? std::nullopt
									   : std::optional<float>(static_cast<float>(key.handSurfaceMillimeters) / 1000.0F),
					.handForward = static_cast<float>(key.handForwardMillimeters) / 1000.0F,
				},
			.level = key.level,
			.view = assets::GameViewConfig::Get().config(),
		}));
		frameCounters.buildMicroseconds +=
			static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count());
		++frameCounters.meshesRebuilt;
		if (!built->error.empty()) {
			if (std::ranges::find(refused, key.figure) == refused.end()) {
				refused.push_back(key.figure);
				LOG_ERROR(Engine, "A figure's mesh was not built: %s", built->error.c_str());
			}
			return nullptr;
		}
		built->mesh.vertices.shrink_to_fit();
		built->mesh.colors.shrink_to_fit();
		built->mesh.indices.shrink_to_fit();
		const size_t bytes = bytesOf(*built);
		cacheBytes += bytes;
		cache.emplace(key, Cached{.mesh = built, .bytes = bytes, .usedFrame = frameIndex});
		return built;
	}

	std::optional<assets::EntitySprite>
	FigureDrawing::record(ecs::World& world, ecs::EntityID entity, const assets::AssetDefinition& def, const ecs::CreaturePose& pose) {
		const auto* location = world.getComponent<ecs::Location>(entity);
		const Look* look = def.figure != nullptr ? lookOf(def) : nullptr;
		if (look == nullptr || location == nullptr) {
			return std::nullopt;
		}
		const assets::FigureDef& figure = *look->figure;

		// The clip: the walk while it moves, else the clip of what it is doing, else standing (section 5.1).
		float speed = 0.0F;
		if (const auto* velocity = world.getComponent<ecs::Velocity>(entity)) {
			speed = glm::length(velocity->value);
		}
		const assets::ClipDef* clip = speed > kMovingSpeed ? figure.clip("walk") : !pose.motion.empty() ? figure.clip(pose.motion) : nullptr;
		if (clip == nullptr) {
			clip = figure.clip("stand");
		}

		// The phase and the eased turn live on the entity; one without the component stands still at its heading.
		ecs::AnimationState	 unkept;
		auto*				 kept = world.getComponent<ecs::AnimationState>(entity);
		ecs::AnimationState& animation = kept != nullptr ? *kept : unkept;
		const bool			 changedClip = animation.clip != clip->name;
		const assets::ClipDef* before = changedClip ? figure.clip(animation.clip) : clip;
		if (changedClip) {
			animation.clip = clip->name;
			animation.phase = 0.0F;
		}
		animation.phase += clip->period > 0.0F	 ? frame.seconds / clip->period
						   : look->legLength > 0.0F ? speed * frame.seconds / (clip->stride * look->legLength)
													: 0.0F;
		animation.phase -= std::floor(animation.phase);

		const auto* rotation = world.getComponent<ecs::Rotation>(entity);
		const float wantedTurn = pose.turnRadians.value_or((rotation != nullptr ? rotation->radians : 0.0F) - std::numbers::pi_v<float> / 2.0F);
		// Lying down or getting up is not a turn on the spot: it takes its turn at once.
		const bool laidOrRose = before == nullptr || before->lying != clip->lying;
		animation.turnRadians = animation.turnRadians.has_value() && !laidOrRose
									? ecs::easedTurn(*animation.turnRadians, wantedTurn, kTurnRadiansPerSecond * frame.seconds)
									: ecs::easedTurn(wantedTurn, wantedTurn, 0.0F);

		const uint8_t level = assets::detailLevelFor(figure.detailLevels, frame.pixelsPerMeter);
		const float	  density = figure.detailLevels[level];
		const bool	  pinned = clip->hands == assets::ClipHands::Pinned && pose.handSurfaceMeters.has_value();
		const FigureKey key{
			.figure = &figure,
			.clip = clip,
			.phaseStep = holdsOnePose(*clip) ? uint16_t{0} : stepOf(animation.phase, figurePhaseSteps(density)),
			.turnStep = stepOf(*animation.turnRadians / kFullTurn, figureTurnSteps(density)),
			.restTopMillimeters = clip->lying && pose.restsOn.has_value() ? millimeters(pose.restsOn->topMeters) : 0,
			.handSurfaceMillimeters = pinned ? millimeters(*pose.handSurfaceMeters) : FigureKey::kNoHandSurface,
			.handForwardMillimeters = pinned ? millimeters(pose.handForwardMeters) : 0,
			.level = level,
		};

		Held& mine = held[entity];
		if (mine.mesh == nullptr || !(mine.key == key)) {
			mine.mesh = meshAt(key, *look);
			mine.key = key;
		} else if (const auto found = cache.find(key); found != cache.end()) {
			found->second.usedFrame = frameIndex;
		}
		mine.frame = frameIndex;
		if (mine.mesh == nullptr) {
			return std::nullopt;
		}
		frameCounters.orderLoops += static_cast<uint32_t>(mine.mesh->orderLoops);

		assets::EntitySprite placed;
		placed.position = world::offset(frame.origin, pose.point.value_or(location->point));
		if (clip->lying && !pose.point.has_value()) {
			// The mesh of a lying figure is about its head; asleep where he stood, his hips stay where he stood.
			const float turn = static_cast<float>(key.turnStep) * kFullTurn / static_cast<float>(figureTurnSteps(density));
			placed.position -= glm::vec2{-std::sin(turn), std::cos(turn)} * look->lyingLength;
		}
		placed.anchorY = restingDrawKey(pose, frame.origin).value_or(assets::figureAnchorY(placed.position.y, clip->lying, mine.mesh->frontGroundY));
		placed.figureMesh = &mine.mesh->mesh;
		return placed;
	}

	void FigureDrawing::endFrame() {
		std::erase_if(held, [this](const auto& entry) { return entry.second.frame != frameIndex; });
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
		frameCounters.cachedMeshes = static_cast<uint32_t>(cache.size());
		frameCounters.cachedBytes = cacheBytes;
	}

} // namespace worldview
