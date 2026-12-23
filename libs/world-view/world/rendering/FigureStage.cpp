#include "FigureStage.h"

#include "world/rendering/PackagedLayout.h"

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/PartsAsset.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <assets/ViewProjection.h>
#include <assets/placement/EntitySprite.h>
#include <assets/placement/WorldDepthSort.h>
#include <ecs/CreaturePose.h>
#include <ecs/figure/WornRoll.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string_view>

namespace worldview {

	namespace {

		constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
		// The moments of a clip its box is measured over.
		constexpr int kBoxPhases = 4;
		// The box over what is measured: room for a coat or a crest of hair the first outfit and the base body have not.
		constexpr float kBoxMargin = 1.06F;

		glm::vec2 turned(glm::vec2 point, float radians) {
			return {point.x * std::cos(radians) - point.y * std::sin(radians), point.x * std::sin(radians) + point.y * std::cos(radians)};
		}

		uint8_t nearestColor(const std::vector<cedar::Color>& palette, const cedar::Color& wanted) {
			const auto apart = [&wanted](const cedar::Color& color) {
				const glm::vec3 difference{color.r - wanted.r, color.g - wanted.g, color.b - wanted.b};
				return difference.x * difference.x + difference.y * difference.y + difference.z * difference.z;
			};
			const auto nearest = std::ranges::min_element(palette, {}, apart);
			return static_cast<uint8_t>(nearest - palette.begin());
		}

		template <typename Named>
		std::vector<FigureOption> namesOf(const std::vector<Named>& entries) {
			std::vector<FigureOption> options;
			options.reserve(entries.size());
			for (const Named& entry : entries) {
				options.push_back({entry.name, entry.name});
			}
			return options;
		}

		void settle(std::string& picked, const std::vector<FigureOption>& options, const std::string& otherwise) {
			if (std::ranges::find(options, picked, &FigureOption::value) == options.end()) {
				picked = otherwise;
			}
		}

		/// Where someone using a surface stands, in the item's frame: its use pose's point, else the middle of its first
		/// use area.
		glm::vec2 standingPoint(const assets::AssetDefinition& item) {
			if (item.usePose->point.has_value()) {
				return *item.usePose->point;
			}
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};
			for (const assets::AreaPolygon& polygon : item.parts->useAreas.front().polygons) {
				for (const glm::vec2& point : polygon.outer) {
					low = glm::min(low, point);
					high = glm::max(high, point);
				}
			}
			return (low + high) / 2.0F;
		}

		/// The triangles of a run of `mesh`'s indices, which count from `firstVertex`, moved by `offset`.
		cedar::TessellatedMesh runOf(const cedar::TessellatedMesh& mesh, size_t firstIndex, size_t indexCount, size_t firstVertex, glm::vec2 offset) {
			constexpr uint32_t	   kUnplaced = std::numeric_limits<uint32_t>::max();
			std::vector<uint32_t>  placedAt(mesh.vertices.size() - firstVertex, kUnplaced);
			cedar::TessellatedMesh run;
			run.indices.reserve(indexCount);
			for (size_t index = firstIndex; index < firstIndex + indexCount; ++index) {
				uint32_t& placed = placedAt[mesh.indices[index]];
				if (placed == kUnplaced) {
					const size_t vertex = firstVertex + mesh.indices[index];
					placed = static_cast<uint32_t>(run.vertices.size());
					run.vertices.emplace_back(mesh.vertices[vertex].x + offset.x, mesh.vertices[vertex].y + offset.y);
					run.colors.push_back(mesh.hasColors() ? mesh.colors[vertex] : cedar::Color{1.0F, 1.0F, 1.0F, 1.0F});
				}
				run.indices.push_back(static_cast<uint16_t>(placed));
			}
			return run;
		}

		struct KeyedPiece {
			float				   key = 0.0F;
			cedar::TessellatedMesh mesh;
		};

	} // namespace

	const assets::AssetDefinition* shownFigure(const std::string& defName) {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		if (def != nullptr && def->garment != nullptr) {
			def = registry.getDefinition(def->garment->fits);
		}
		return def != nullptr && def->figure != nullptr ? def : nullptr;
	}

	std::vector<FigureOption> clipOptions(const assets::FigureDef& figure) {
		return namesOf(figure.clips);
	}

	std::vector<FigureOption> postureOptions(const assets::FigureDef& figure) {
		std::vector<FigureOption> options = namesOf(figure.postures);
		options.insert(options.begin(), {"", "none"});
		return options;
	}

	std::vector<FigureOption> outfitOptions(const assets::FigureDef& figure) {
		return namesOf(figure.outfits);
	}

	std::vector<FigureOption> hairOptions(const assets::FigureDef& figure) {
		std::vector<FigureOption> options;
		for (const assets::HairStyleDef& style : figure.hair.styles) {
			options.push_back({style.name, style.label.empty() ? style.name : style.label});
		}
		return options;
	}

	std::vector<FigureOption> beardOptions() {
		std::vector<FigureOption> options;
		for (const std::string_view name : assets::kBeardNames) {
			options.push_back({std::string(name), std::string(name)});
		}
		return options;
	}

	FigurePicks openingPicks(const assets::FigureDef& figure) {
		const assets::BodyParameters& base = figure.body.base;
		return {
			.clip = std::string(assets::kStandClip),
			.posture = {},
			.outfit = figure.outfits.empty() ? std::string() : figure.outfits.front().name,
			.body =
				{
					.height = base.height,
					.legs = base.legs,
					.shoulders = base.shoulders,
					.hips = base.hips,
					.girth = base.girth,
					.muscle = base.muscle,
					.chest = base.chest,
					.head = base.head,
					.skin = nearestColor(figure.body.skins, base.skin),
					.hairColor = nearestColor(figure.body.hairColors, base.hairColor),
					.hairStyle = base.hairStyle,
					.beard = base.beard,
				},
		};
	}

	FigurePicks settledPicks(const assets::FigureDef& figure, FigurePicks picks) {
		const FigurePicks opening = openingPicks(figure);
		settle(picks.clip, clipOptions(figure), opening.clip);
		settle(picks.posture, postureOptions(figure), opening.posture);
		settle(picks.outfit, outfitOptions(figure), opening.outfit);
		settle(picks.body.hairStyle, hairOptions(figure), opening.body.hairStyle);
		for (const ecs::BodyField& field : ecs::kBodyFields) {
			const BodyLimits limits = bodyLimits(figure, field);
			picks.body.*field.value = std::clamp(picks.body.*field.value, limits.least, limits.most);
		}
		if (picks.body.skin >= figure.body.skins.size()) {
			picks.body.skin = opening.body.skin;
		}
		if (picks.body.hairColor >= figure.body.hairColors.size()) {
			picks.body.hairColor = opening.body.hairColor;
		}
		if (picks.level.has_value() && *picks.level >= figure.detailLevels.size()) {
			picks.level.reset();
		}
		return picks;
	}

	BodyLimits bodyLimits(const assets::FigureDef& figure, const ecs::BodyField& field) {
		const assets::BodyRanges& ranges = figure.body.ranges;
		return {.least = ranges.least(ranges.*field.range), .most = ranges.most(ranges.*field.range)};
	}

	ecs::Body largestBody(const assets::FigureDef& figure) {
		ecs::Body body = openingPicks(figure).body;
		for (const ecs::BodyField& field : ecs::kBodyFields) {
			body.*field.value = bodyLimits(figure, field).most;
		}
		return body;
	}

	assets::FigureLook shownLook(const std::string& defName, const FigurePicks& picks) {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition& def = *registry.getDefinition(defName);
		if (def.garment != nullptr) {
			return personLook(def, &picks.body, nullptr);
		}
		const assets::OutfitDef* outfit = def.figure->outfit(picks.outfit); // none for a figure with no outfits
		const ecs::WornLooks	 worn = outfit != nullptr ? ecs::wornOutfit(*outfit, registry) : ecs::WornLooks{};
		return personLook(def, &picks.body, &worn);
	}

	std::optional<StageItem> stageItem(const assets::ClipDef& clip) {
		const bool holds = clip.hands == assets::ClipHands::Holding;
		const bool pinned = clip.hands == assets::ClipHands::Pinned;
		if (clip.lying || (!clip.seated && !holds && !pinned)) {
			return std::nullopt;
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		std::vector<std::string>	 names = registry.getDefinitionNames();
		std::ranges::sort(names);
		for (const std::string& name : names) {
			const assets::AssetDefinition* def = registry.getDefinition(name);
			if (def->parts == nullptr) {
				continue;
			}
			if (holds) {
				if (def->category == assets::ItemCategory::Furniture && cratedItem(name).itemTemplate != 0) {
					return StageItem{StageItem::Use::Carried, def};
				}
				continue;
			}
			if (!def->usePose.has_value() || def->usePose->motion != clip.name) {
				continue;
			}
			const assets::UsePose& use = *def->usePose;
			if (clip.seated && use.restTopMeters.has_value() && use.point.has_value()) {
				return StageItem{StageItem::Use::Seat, def};
			}
			if (pinned && use.hands.has_value() && (use.point.has_value() || !def->parts->useAreas.empty())) {
				return StageItem{StageItem::Use::Surface, def};
			}
		}
		return std::nullopt;
	}

	FigureStaging stageFigure(const assets::FigureDef& figure, const FigurePicks& picks, float phase) {
		const auto			   finest = static_cast<uint8_t>(figure.detailLevels.size() - 1);
		const uint8_t		   level = picks.level.value_or(finest);
		const float			   density = figure.detailLevels[level];
		const assets::ClipDef& clip = *figure.clip(picks.clip);
		FigureStaging		   staging{
				  .key =
					  {
						  .figure = &figure,
						  .clip = &clip,
						  .posture = picks.posture.empty() || clip.lying ? nullptr : figure.posture(picks.posture),
						  .phaseStep = holdsOnePose(clip) ? uint16_t{0} : figureStep(phase, figurePhaseSteps(density)),
						  .turnStep = figureStep(picks.turnRadians / kFullTurn, figureTurnSteps(density)),
						  .viewpoint = picks.viewpoint,
						  .level = level,
				  },
				  .item = stageItem(clip),
		  };
		if (!staging.item.has_value()) {
			return staging;
		}
		FigureKey&	key = staging.key;
		const float turn = figureTurn(key);
		if (staging.item->use == StageItem::Use::Carried) {
			if (!staging.drawsItem()) {
				return staging;
			}
			const assets::FigureCarried box = crateBox(cratedItem(staging.item->def->defName));
			staging.itemTurnQuanta = assets::turnQuantaFromRadians(turn);
			key.carriedHalfWidthMillimeters = std::max(1, keyMillimeters(box.halfWidth));
			key.carriedHalfDepthMillimeters = keyMillimeters(box.halfDepth);
			key.carriedHalfHeightMillimeters = keyMillimeters(box.halfHeight);
			return staging;
		}
		// The item is turned so that he, facing as its use pose has him, faces the way picked.
		const assets::UsePose& use = *staging.item->def->usePose;
		const glm::vec2		   standing = standingPoint(*staging.item->def);
		const float			   facing = use.facingRadians.value_or(ecs::turnToward(-standing));
		staging.itemTurnQuanta = assets::turnQuantaFromRadians(turn - facing);
		const float itemTurn = assets::turnRadiansFromQuanta(staging.itemTurnQuanta);
		staging.itemFromFigure = -turned(standing, itemTurn);
		if (staging.item->use == StageItem::Use::Surface) {
			key.handSurfaceMillimeters = keyMillimeters(use.hands->topMeters);
			key.handForwardMillimeters = keyMillimeters(ecs::handForwardMeters(use.hands->outline, standing, turned({0.0F, 1.0F}, facing)));
			return staging;
		}
		key.turnStep = 0;
		key.restTurnRadians = itemTurn + facing;
		key.restTopMillimeters = keyMillimeters(*use.restTopMeters);
		if (!staging.drawsItem()) {
			return staging;
		}
		key.seat = staging.item->def;
		key.seatTurnQuanta = staging.itemTurnQuanta;
		key.seatAcrossMillimeters = keyMillimeters(staging.itemFromFigure.x);
		key.seatAlongMillimeters = keyMillimeters(staging.itemFromFigure.y);
		return staging;
	}

	const assets::ItemView& FigureStager::viewOf(uint32_t templateId, uint32_t turnQuanta, float pixelsPerMeter) {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition& def = *registry.templateRecord(templateId).def;
		const uint8_t				   level = assets::detailLevelFor(def.detailLevels, pixelsPerMeter);
		auto						   kept = std::ranges::find_if(views, [&](const KeptView& view) {
			  return view.templateId == templateId && view.turnQuanta == turnQuanta && view.level == level && view.generation == registry.generation();
		  });
		if (kept == views.end()) {
			views.push_back({
				.templateId = templateId,
				.turnQuanta = turnQuanta,
				.level = level,
				.generation = registry.generation(),
				.view = assets::buildItemMesh(def, turnQuanta, level, assets::GameViewConfig::Get().config()),
			});
			kept = views.end() - 1;
		}
		kept->usedBuild = builds;
		return kept->view;
	}

	StagedFigure FigureStager::build(const FigureStaging& staging, const assets::FigureLook& look) {
		++builds;
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const FigureKey&	   key = staging.key;
		const float			   turn = figureTurn(key);
		const float			   density = key.figure->detailLevels[key.level];
		StagedFigure		   staged{.pose = figurePose(key, look)};
		glm::vec2			   fromStage{0.0F}; // his origin over the ground
		if (key.clip->lying) {
			// The mesh is about his head: his hips are in the middle, as they stay where he stood when he lies down.
			const float toHips = look.body.boneLengths[assets::SkeletonDef::kSpineBone] + look.body.boneLengths[assets::SkeletonDef::kNeckBone];
			fromStage = -turned({0.0F, toHips}, turn);
		} else if (staging.drawsItem() && staging.item->use == StageItem::Use::Surface) {
			fromStage = -staging.itemFromFigure / 2.0F;
		}
		staged.figureOrigin =
			assets::projectToView({fromStage, 0.0F}, assets::viewProjection(key.viewpoint, assets::GameViewConfig::Get().config()));
		const assets::FigureMesh mesh = buildFigureMesh(key, look);
		staged.vertices = mesh.mesh.vertices.size();
		staged.triangles = mesh.mesh.getTriangleCount();
		staged.slices = mesh.slices.size();
		staged.orderLoops = mesh.orderLoops;
		staged.error = mesh.error;
		if (!mesh.error.empty()) {
			return staged;
		}

		const glm::vec2 origin = staged.figureOrigin;
		const auto		stripOf = [&](uint32_t templateId, uint32_t strip, glm::vec2 position) {
			 const assets::ItemView& view = viewOf(templateId, staging.itemTurnQuanta, density);
			 return strip < view.strips.size() ? runOf(view.mesh, view.strips[strip].firstIndex, view.strips[strip].indexCount, 0, origin + position)
											   : cedar::TessellatedMesh{};
		};
		if (!staging.drawsItem()) {
			staged.pieces.push_back(runOf(mesh.mesh, 0, mesh.mesh.indices.size(), 0, origin));
		} else if (staging.item->use == StageItem::Use::Carried) {
			// Under the thing, the thing, over it.
			const CratedItem&				  crated = cratedItem(staging.item->def->defName);
			std::vector<assets::EntitySprite> records;
			cratedRecords(crated, carriedGroundFromFigure(*mesh.carry, crateBox(crated)), staging.itemTurnQuanta, records, nullptr);
			staged.pieces.push_back(runOf(mesh.mesh, 0, mesh.carry->indexCount, 0, origin));
			for (const assets::EntitySprite& record : records) {
				staged.pieces.push_back(stripOf(record.templateId, record.strip, record.position));
			}
			staged.pieces.push_back(
				runOf(mesh.mesh, mesh.carry->indexCount, mesh.mesh.indices.size() - mesh.carry->indexCount, mesh.carry->vertexCount, origin)
			);
		} else {
			const uint32_t					 templateId = registry.templateId(staging.item->def->defName, {});
			const assets::StripLayout&		 layout = registry.stripLayout(templateId, staging.itemTurnQuanta)->layout;
			const glm::vec2					 item = staging.itemFromFigure;
			std::vector<KeyedPiece>			 keyed;
			std::vector<assets::GroundSpan>	 spans;
			for (uint32_t strip = 0; strip < layout.strips.size(); ++strip) {
				const assets::ItemStrip& cut = layout.strips[strip];
				const float				 stripKey = assets::computeAnchorY(item.y, cut.anchorLocalY, 1.0F);
				keyed.push_back({stripKey, stripOf(templateId, strip, item)});
				if (!cut.flat) {
					spans.push_back({.minX = item.x + cut.minX, .maxX = item.x + cut.maxX, .backY = item.y + cut.backLocalY, .frontKey = stripKey});
				}
			}
			if (mesh.slices.empty()) {
				keyed.push_back({assets::figureKeyBeside(0.0F, mesh.minX, mesh.maxX, spans), runOf(mesh.mesh, 0, mesh.mesh.indices.size(), 0, origin)});
			}
			for (const assets::FigureSlice& slice : mesh.slices) {
				keyed.push_back({figureSliceKey(slice, item.y, 0.0F), runOf(mesh.mesh, slice.firstIndex, slice.indexCount, slice.firstVertex, origin)});
			}
			std::ranges::stable_sort(keyed, {}, &KeyedPiece::key);
			for (KeyedPiece& piece : keyed) {
				staged.pieces.push_back(std::move(piece.mesh));
			}
		}
		std::erase_if(views, [this](const KeptView& view) { return view.usedBuild != builds; });

		staged.low = glm::vec2{std::numeric_limits<float>::max()};
		staged.high = glm::vec2{std::numeric_limits<float>::lowest()};
		for (const cedar::TessellatedMesh& piece : staged.pieces) {
			for (const cedar::Vec2& vertex : piece.vertices) {
				staged.low = glm::min(staged.low, glm::vec2{vertex.x, vertex.y});
				staged.high = glm::max(staged.high, glm::vec2{vertex.x, vertex.y});
			}
		}
		return staged;
	}

	FigureCounts figureCounts(std::span<const std::optional<StagedFigure>> steps, size_t shown) {
		FigureCounts counts;
		for (const std::optional<StagedFigure>& step : steps) {
			if (step.has_value() && !step->error.empty()) {
				counts.error = step->error;
				return counts;
			}
		}
		counts.wholeClip = std::ranges::all_of(steps, [](const std::optional<StagedFigure>& step) { return step.has_value(); });
		for (const std::optional<StagedFigure>& step : counts.wholeClip ? steps : steps.subspan(shown, 1)) {
			counts.triangles = std::max(counts.triangles, step->triangles);
			counts.vertices = std::max(counts.vertices, step->vertices);
			counts.slices = std::max(counts.slices, step->slices);
			counts.orderLoops = std::max(counts.orderLoops, step->orderLoops);
		}
		return counts;
	}

	StageBox stageBox(
		const assets::AssetDefinition& def,
		const std::string&			   clip,
		const std::string&			   posture,
		assets::Viewpoint			   viewpoint,
		int							   turns
	) {
		const assets::FigureDef& figure = *def.figure;
		FigurePicks				 picks = openingPicks(figure);
		picks.clip = clip;
		picks.posture = posture;
		picks.viewpoint = viewpoint;
		picks.body = largestBody(figure);
		picks.level = assets::referenceDetailLevel(figure.detailLevels);
		const assets::FigureLook look = personLook(def, &picks.body, nullptr);
		const int				 phases = holdsOnePose(*figure.clip(clip)) ? 1 : kBoxPhases;
		FigureStager			 stager;
		StageBox				 box{.low = glm::vec2{std::numeric_limits<float>::max()}, .high = glm::vec2{std::numeric_limits<float>::lowest()}};
		for (int turn = 0; turn < turns; ++turn) {
			picks.turnRadians = kFullTurn * static_cast<float>(turn) / static_cast<float>(turns);
			for (int phase = 0; phase < phases; ++phase) {
				const StagedFigure staged =
					stager.build(stageFigure(figure, picks, static_cast<float>(phase) / static_cast<float>(phases)), look);
				if (staged.error.empty()) {
					box.low = glm::min(box.low, staged.low);
					box.high = glm::max(box.high, staged.high);
				}
			}
		}
		const glm::vec2 middle = (box.low + box.high) / 2.0F;
		const glm::vec2 reach = (box.high - box.low) / 2.0F * kBoxMargin;
		return {.low = middle - reach, .high = middle + reach};
	}

	std::vector<std::pair<size_t, size_t>> skeletonLines(const assets::SkeletonDef& skeleton) {
		std::vector<std::pair<size_t, size_t>> lines{{assets::kRootJoint, assets::kSpineTopJoint}, {assets::kSpineTopJoint, assets::kHeadJoint}};
		for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
			const size_t mount = skeleton.limbs[limb].mount == skeleton.spineTopJoint ? assets::kSpineTopJoint : assets::kRootJoint;
			for (const size_t side : {assets::kLeftSide, assets::kRightSide}) {
				lines.emplace_back(mount, assets::limbJoint(limb, side, 0));
				for (size_t bone = 0; bone < 3; ++bone) {
					lines.emplace_back(assets::limbJoint(limb, side, bone), assets::limbJoint(limb, side, bone + 1));
				}
			}
		}
		return lines;
	}

} // namespace worldview
