#include "FigureKey.h"

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <assets/figure/FigureSlices.h>
#include <assets/placement/WorldDepthSort.h>
#include <cedar/utils/Log.h>
#include <ecs/figure/BodyRoll.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

namespace worldview {

	namespace {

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

		uint16_t steps(float perDensity, float pixelsPerMeter, uint32_t least, uint32_t most) {
			const auto wanted = static_cast<uint32_t>(std::ceil(std::max(perDensity * pixelsPerMeter, 1.0F)));
			return static_cast<uint16_t>(std::clamp(std::bit_ceil(wanted), least, most));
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
			};
		}

		/// What a build's mesh is made from, at its key's own steps.
		assets::FigureMeshArgs meshArgs(const FigureBuild& build, const assets::FigureLook& look, const assets::CoverCloth* cloth) {
			const FigureKey& key = build.key;
			const float		 density = key.figure->detailLevels[key.level];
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
				.seat = build.seat.has_value() ? &*build.seat : nullptr,
				.carried = build.carried.has_value() ? &*build.carried : nullptr,
				.posture = key.posture,
				.level = key.level,
				.viewpoint = key.viewpoint,
				.view = *build.view,
			};
		}

	} // namespace

	uint16_t figureStep(float share, uint16_t count) {
		const float wrapped = share - std::floor(share);
		return static_cast<uint16_t>(static_cast<uint32_t>(std::lround(wrapped * static_cast<float>(count))) % count);
	}

	bool holdsOnePose(const assets::ClipDef& clip) {
		return std::ranges::all_of(clip.drives, [](const assets::ClipDrive& drive) { return drive.amp == 0.0F; });
	}

	int32_t keyMillimeters(float meters) {
		return static_cast<int32_t>(std::lround(meters * 1000.0F));
	}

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
		mix(static_cast<size_t>(key.viewpoint));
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
			(static_cast<size_t>(static_cast<uint32_t>(key.carriedHalfHeightMillimeters)) << 1));
		return hash;
	}

	assets::FigureLook personLook(const assets::AssetDefinition& def, const ecs::Body* body, const ecs::Worn* worn) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		assets::FigureLook			 look = *assets::figureLook(def, registry);
		if (body != nullptr) {
			look.body = assets::resolveBody(*look.figure, ecs::bodyParameters(*body, *look.figure));
			if (look.figure->hair.style(body->hairStyle) == nullptr) {
				LOG_WARNING(Engine, "The hair style '%s' is not in %s's hair file: drawn with no hair", body->hairStyle.c_str(), def.defName.c_str());
			}
		}
		if (worn != nullptr) {
			look.garments.clear();
			look.outfit.clear();
			for (const ecs::Worn::Garment& garment : worn->garments) {
				assets::wearGarment(look, registry, garment.defName, garment.colors);
			}
		}
		return look;
	}

	FigureBuild figureBuild(const FigureKey& key) {
		return {.key = key, .seat = seatOf(key), .carried = carriedOf(key), .view = &assets::GameViewConfig::Get().config()};
	}

	assets::FigureMesh buildFigureMesh(const FigureBuild& build, const assets::FigureLook& look, const assets::CoverCloth* cloth) {
		return assets::buildFigureMesh(meshArgs(build, look, cloth));
	}

	assets::FigureMesh buildFigureOutline(const FigureBuild& build, const assets::FigureLook& look, const assets::CoverCloth* cloth) {
		assets::FigureMeshArgs args = meshArgs(build, look, cloth);
		args.level = assets::referenceDetailLevel(build.key.figure->detailLevels);
		args.outlineHulls = true;
		return assets::buildFigureMesh(args);
	}

	assets::FigurePose figurePose(const FigureBuild& build, const assets::FigureLook& look) {
		return assets::poseOf(meshArgs(build, look, nullptr));
	}

	assets::FigureCarried crateBox(const CratedItem& crated) {
		return {.halfWidth = crated.halfExtent.x, .halfDepth = crated.halfExtent.y, .halfHeight = crated.heightMeters / 2.0F};
	}

	glm::vec2 carriedGroundFromFigure(const assets::FigureCarry& carry, const assets::FigureCarried& box) {
		return carry.point -
			   assets::projectToView({0.0F, 0.0F, box.halfHeight}, assets::gameProjection(assets::GameViewConfig::Get().config()));
	}

	float figureSliceKey(const assets::FigureSlice& slice, float seatY, float figureY) {
		const float strip = assets::computeAnchorY(seatY, slice.anchorLocalY, 1.0F);
		const float stands = figureY + slice.frontY;
		if (slice.before) {
			return std::min(std::nextafter(strip, -std::numeric_limits<float>::infinity()), stands);
		}
		const float after = std::nextafter(strip, std::numeric_limits<float>::infinity());
		return slice.afterItem ? std::max(after, stands) : after;
	}

} // namespace worldview
