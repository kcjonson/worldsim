#include "world/rendering/CropRenderer.h"

#include "world/rendering/RowsCamera.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/BakedEntityMesh.h>
#include <cedar/graphics/Rect.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/vector/MeshBounds.h>
#include <core/IntegerDivision.h>
#include <polygon/Polygon.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>
#include <utility>

namespace worldview {

	namespace {

		// Of a block. Small enough that close up most of a field is out of view and isn't sent.
		constexpr std::int32_t kSlotsASide = 32;

		// What a mesh has room for in one draw.
		constexpr std::uint32_t kStandsInABlock = kSlotsASide * kSlotsASide;

		// At most 4096 stands are listed in one.
		constexpr std::size_t kBlocksAFrame = 4;

		const cedar::TessellatedMesh* templateOf(const assets::AssetDefinition& crop, assets::TreeTraits traits) {
			return assets::AssetRegistry::Get().getTemplate(crop.defName, traits);
		}

		// The blocks that hold all stands on `ground`. They are counted from the rows' origin, so a patch that grows keeps those
		// it has.
		std::vector<fields::StandBlock> blocksOver(const std::vector<geometry::RegionPolygon>& ground, std::int64_t standMm) {
			const fields::StandBlock all = fields::blockOver(ground, standMm);
			const auto				 firstAt = [](std::int32_t place) {
				  return static_cast<std::int32_t>(geometry::floorDiv(place, kSlotsASide)) * kSlotsASide;
			};
			std::vector<fields::StandBlock> blocks;
			for (std::int32_t row = firstAt(all.rows.first); row < all.rows.end; row += kSlotsASide) {
				for (std::int32_t slot = firstAt(all.slots.first); slot < all.slots.end; slot += kSlotsASide) {
					blocks.push_back(
						{.rows = {.first = row, .end = row + kSlotsASide}, .slots = {.first = slot, .end = slot + kSlotsASide}}
					);
				}
			}
			return blocks;
		}

		std::int64_t standMillimetersOf(std::uint32_t crop) {
			return fields::standMillimeters(*assets::AssetRegistry::Get().getDefinitionById(crop)->cultivation);
		}

		// Stands the block's stands upright with the ground turned by `turn` and its rows by `rowTurn` more.
		void standUpright(CropRenderer::Block& block, double turn, double rowTurn) {
			for (CropRenderer::List& list : block.lists) {
				for (cedar::InstanceData& instance : list.instances) {
					instance.rotation = static_cast<float>(-(turn + rowTurn));
				}
			}
			block.uprightAtTurn = turn;
		}

		// Puts each list in the order its stands are down the screen, as they stand upright.
		void putInOrder(CropRenderer::Block& block, double rowTurn) {
			const world::ViewTurn axes(block.uprightAtTurn + rowTurn);
			for (CropRenderer::List& list : block.lists) {
				std::ranges::sort(list.instances, {}, [&axes](const cedar::InstanceData& instance) {
					return axes.toView(glm::vec2(instance.worldPosition)).y;
				});
			}
			block.orderedAtTurn = block.uprightAtTurn;
		}

	} // namespace

	bool CropRenderer::Growing::looksLike(const Growing& other) const {
		if (isPastRipe || other.isPastRipe) {
			return isPastRipe == other.isPastRipe;
		}
		const bool isOneStage = slowest == fastest && other.slowest == other.fastest && slowest == other.slowest;
		return isOneStage || degreeDays == other.degreeDays;
	}

	CropRenderer::CropRenderer()
		: CropRenderer(templateOf) {}

	CropRenderer::CropRenderer(ShapeFn shapeOf)
		: shapeOf(std::move(shapeOf)) {}

	void CropRenderer::follow(const SownGround& sown, const assets::RenderFrame& frame) {
		const assets::AssetRegistry&			registry = assets::AssetRegistry::Get();
		const std::vector<fields::GroundPatch>& grounds = sown.worked.patches();
		patches.resize(grounds.size());
		followReaping(sown.worked);
		bool hasUploaded = false;
		for (std::size_t index = 0; index < grounds.size(); ++index) {
			Patch&						   patch = patches[index];
			const fields::GroundPatch&	   ground = grounds[index];
			const fields::Planting* const  planting = ground.ground.empty() ? nullptr : sown.plantings.get(ground.use.planting);
			const assets::AssetDefinition* plant = planting != nullptr ? registry.getDefinitionById(planting->sowing.crop) : nullptr;
			if (plant == nullptr || !plant->cultivation) {
				patch = {};
				continue;
			}
			Crop& crop = crops[planting->sowing.crop];
			if (!crop.isWhole) {
				if (!hasUploaded) {
					uploadNext(crop, *plant);
					hasUploaded = true;
				}
				continue;
			}

			const assets::Cultivation& cultivation = *plant->cultivation;
			const double			   degreeDays = planting->growth.degreeDays;
			const Growing			   growing{
							 .degreeDays = degreeDays,
							 .slowest = fields::stagesBegun(cultivation, fields::standDegreeDays(degreeDays, -fields::kMostAhead)),
							 .fastest = fields::stagesBegun(cultivation, fields::standDegreeDays(degreeDays, fields::kMostAhead)),
							 .isPastRipe = fields::isPastRipe(cultivation, planting->growth, sown.pace),
			 };
			const bool isShown = patch.shown && !patch.isToBeListedAgain && patch.shown->revision == ground.revision &&
								 patch.shown->growing.looksLike(growing);
			if (patch.next || isShown) {
				continue;
			}
			patch.next = Lists{
				.rows = ground.rows,
				.planting = planting->id,
				.crop = planting->sowing.crop,
				.revision = ground.revision,
				.growing = growing,
				.blocks = {},
				.standsByClass = std::vector<std::uint32_t>(plant->ageClasses.size()),
			};
			if (growing.fastest > 0) {
				patch.toList = blocksOver(ground.ground, fields::standMillimeters(cultivation));
			}
			patch.isToBeListedAgain = false;
			queue.push_back(index);
		}

		std::size_t left = kBlocksAFrame;
		while (!queue.empty() && left > 0) {
			const std::size_t index = queue.front();
			Patch&			  patch = patches[index];
			if (!patch.next) {
				queue.pop_front(); // its planting has gone
				continue;
			}
			for (; !patch.toList.empty() && left > 0; --left) {
				// The ground as it is now: a change since the lists were begun has them made again after this.
				const assets::AssetDefinition& plant = *registry.getDefinitionById(patch.next->crop);
				listBlock(*patch.next, grounds[index].ground, plant, patch.toList.back(), frame);
				patch.toList.pop_back();
				++listed;
			}
			if (patch.toList.empty()) {
				patch.shown = std::exchange(patch.next, std::nullopt);
				for (const Reaped& reaped : patch.reaped) {
					if (!reaped.endedAt || *reaped.endedAt > patch.shown->revision) {
						takeOutPassed(*patch.shown, reaped.stretch);
					}
				}
				queue.pop_front();
			}
		}
	}

	void CropRenderer::followReaping(const fields::WorkedGround& worked) {
		const std::vector<fields::GroundPatch>& grounds = worked.patches();
		for (const fields::Stretch& stretch : worked.stretches()) {
			if (stretch.strip.work != fields::StripWork::Reap || stretch.strip.patch >= patches.size()) {
				continue;
			}
			Patch& patch = patches[stretch.strip.patch];
			if (!patch.shown) {
				continue;
			}
			const auto isOf = [&stretch](const Reaped& each) {
				return !each.endedAt && each.stretch.strip == stretch.strip && each.stretch.from == stretch.from &&
					   each.stretch.ground == stretch.ground;
			};
			const std::int64_t standMm = standMillimetersOf(patch.shown->crop);
			const auto		   slotsAt = [standMm](std::int64_t along) {
				return geometry::floorDiv(along - standMm / 2, standMm);
			};
			auto its = std::ranges::find_if(patch.reaped, isOf);
			if (its == patch.reaped.end()) {
				patch.reaped.push_back({.stretch = stretch, .slots = slotsAt(stretch.from), .endedAt = std::nullopt});
				its = std::prev(patch.reaped.end());
			}
			its->stretch.workedMm = stretch.workedMm;
			if (const std::int64_t slots = slotsAt(stretch.reached()); slots != its->slots) {
				its->slots = slots;
				takeOutPassed(*patch.shown, its->stretch);
			}
		}
		for (std::size_t index = 0; index < patches.size(); ++index) {
			Patch& patch = patches[index];
			for (Reaped& reaped : patch.reaped) {
				const fields::Stretch* now = worked.stretchOn(reaped.stretch.strip);
				const bool			   isGone = now == nullptr || now->from != reaped.stretch.from || now->ground != reaped.stretch.ground;
				if (!reaped.endedAt && isGone) {
					reaped.endedAt = grounds[index].revision;
					// Too little was done of it to be cut.
					patch.isToBeListedAgain = patch.isToBeListedAgain || (patch.shown && patch.shown->revision == *reaped.endedAt);
				}
			}
			std::erase_if(patch.reaped, [&patch](const Reaped& reaped) {
				return reaped.endedAt && patch.shown && patch.shown->revision >= *reaped.endedAt;
			});
		}
	}

	void CropRenderer::takeOutPassed(Lists& lists, const fields::Stretch& stretch) {
		const std::int64_t		standMm = standMillimetersOf(lists.crop);
		const std::int64_t		reached = stretch.reached();
		const std::int64_t		low = std::min(stretch.from, reached);
		const std::int64_t		high = std::max(stretch.from, reached);
		const geometry::TreeBox box = fields::boxOf(stretch.ground.outer);
		const std::int64_t		halfBlockMm = kSlotsASide * standMm / 2;
		for (Block& block : lists.blocks) {
			if (block.middle.x + halfBlockMm < low || block.middle.x - halfBlockMm > high ||
				static_cast<double>(block.middle.y + halfBlockMm) < box.lowY ||
				static_cast<double>(block.middle.y - halfBlockMm) > box.highY) {
				continue;
			}
			// A stand is off the middle of its slot, which alone says whether it is on the ground.
			const auto middleOf = [standMm](std::int64_t blockMiddle, float meters) {
				const std::int64_t at =
					blockMiddle + std::llround(static_cast<double>(meters) * static_cast<double>(geometry::kMillimetersPerMeter));
				return geometry::floorDiv(at, standMm) * standMm + standMm / 2;
			};
			const auto isPassed = [&](const cedar::InstanceData& instance) {
				const geometry::Vec2i64 middle{
					middleOf(block.middle.x, instance.worldPosition.x), middleOf(block.middle.y, instance.worldPosition.y)
				};
				return middle.x >= low && middle.x <= high &&
					   geometry::pointInRegion(middle, stretch.ground) != geometry::PointInPolygon::Outside;
			};
			for (List& list : block.lists) {
				std::erase_if(list.instances, isPassed);
			}
			std::erase_if(block.lists, [](const List& list) { return list.instances.empty(); });
		}
	}

	void CropRenderer::uploadNext(Crop& crop, const assets::AssetDefinition& plant) const {
		crop.stages.resize(plant.ageClasses.size());
		for (std::size_t ageClass = 0; ageClass < crop.stages.size(); ++ageClass) {
			Stage& stage = crop.stages[ageClass];
			if (stage.variants.size() >= plant.ageClasses[ageClass].variants) {
				continue;
			}
			const assets::TreeTraits traits{
				.ageClass = static_cast<std::uint8_t>(ageClass),
				.variant = static_cast<std::uint16_t>(stage.variants.size()),
			};
			cedar::InstancedMeshHandle&			handle = stage.variants.emplace_back(); // left empty it draws nothing
			const cedar::TessellatedMesh* const mesh = shapeOf(plant, traits);
			if (mesh == nullptr || mesh->vertices.empty()) {
				return;
			}
			handle = cedar::Primitives::uploadInstancedMesh(*mesh, kStandsInABlock);
			stage.heightMeters = std::max(stage.heightMeters, cedar::computeBounds(*mesh).height);
			for (const cedar::Vec2& vertex : mesh->vertices) {
				stage.reachMeters = std::max(stage.reachMeters, glm::length(glm::vec2(vertex)));
			}
			for (std::size_t corner = 0; corner + 2 < mesh->indices.size(); corner += 3) {
				const std::size_t one = mesh->indices[corner];
				const std::size_t two = mesh->indices[corner + 1];
				const std::size_t three = mesh->indices[corner + 2];
				const glm::dvec2  first = glm::dvec2(mesh->vertices[two]) - glm::dvec2(mesh->vertices[one]);
				const glm::dvec2  second = glm::dvec2(mesh->vertices[three]) - glm::dvec2(mesh->vertices[one]);
				glm::dvec4		  color(1.0);
				if (mesh->hasColors()) {
					color = (glm::dvec4(mesh->colors[one].toVec4()) + glm::dvec4(mesh->colors[two].toVec4()) +
							 glm::dvec4(mesh->colors[three].toVec4())) /
							3.0;
				}
				const double area = std::abs(first.x * second.y - first.y * second.x) / 2.0 * color.a;
				stage.paintedArea += area;
				stage.painted += glm::dvec3(color) * area;
			}
			return;
		}
		crop.isWhole = true;
	}

	void CropRenderer::listBlock(
		Lists&										lists,
		const std::vector<geometry::RegionPolygon>& ground,
		const assets::AssetDefinition&				plant,
		const fields::StandBlock&					block,
		const assets::RenderFrame&					frame
	) const {
		const assets::Cultivation& cultivation = *plant.cultivation;
		const std::vector<Stage>&  stages = crops.at(lists.crop).stages;
		const std::int64_t		   standMm = fields::standMillimeters(cultivation);

		Block made;
		made.middle = {(block.slots.first + block.slots.end) * standMm / 2, (block.rows.first + block.rows.end) * standMm / 2};
		for (const fields::Stand& stand : fields::standsIn(ground, lists.planting, standMm, block)) {
			++lists.stands;
			std::uint8_t ageClass = cultivation.pastRipe;
			if (!lists.growing.isPastRipe) {
				const std::size_t begun = fields::stagesBegun(cultivation, fields::standDegreeDays(lists.growing.degreeDays, stand.ahead));
				if (begun == 0) {
					continue;
				}
				ageClass = cultivation.stages[begun - 1].ageClass;
			}
			++lists.standsByClass[ageClass];
			const auto variant = static_cast<std::uint16_t>(fields::variantOf(stand, plant.ageClasses[ageClass].variants));
			auto	   list =
				std::ranges::find_if(made.lists, [&](const List& each) { return each.ageClass == ageClass && each.variant == variant; });
			if (list == made.lists.end()) {
				made.lists.push_back(List{.ageClass = ageClass, .variant = variant, .instances = {}});
				list = std::prev(made.lists.end());
			}
			const geometry::Vec2i64 fromMiddle = stand.at - made.middle;
			const glm::vec2			at = glm::vec2(
				glm::dvec2(static_cast<double>(fromMiddle.x), static_cast<double>(fromMiddle.y)) /
				static_cast<double>(geometry::kMillimetersPerMeter)
			);
			list->instances.emplace_back(cedar::Vec2(at.x, at.y), 0.0F, stand.size, cedar::Color::white());
			made.reachMeters = std::max(made.reachMeters, glm::length(at) + stages[ageClass].reachMeters * stand.size);
		}
		if (made.lists.empty()) {
			return;
		}
		std::ranges::sort(made.lists, {}, [](const List& list) { return std::tuple(list.ageClass, list.variant); });
		const world::GroundTurn& onScreen = frame.ground();
		standUpright(made, onScreen.laidFor(onScreen.footing(lists.rows.frame).turn), rowRadians(lists.rows));
		putInOrder(made, rowRadians(lists.rows));
		lists.blocks.push_back(std::move(made));
	}

	std::vector<cedar::Color> CropRenderer::overSoil(float pixelsPerMeter) const {
		std::vector<cedar::Color> colors;
		colors.reserve(patches.size());
		for (const Patch& patch : patches) {
			glm::dvec3 color(0.0);
			double	   hidden = 0.0;
			if (patch.shown && patch.shown->stands > 0) {
				const assets::AssetDefinition& plant = *assets::AssetRegistry::Get().getDefinitionById(patch.shown->crop);
				const std::vector<Stage>&	   stages = crops.at(patch.shown->crop).stages;
				const double				   standMeters = static_cast<double>(plant.cultivation->standWidthMeters);
				for (std::size_t ageClass = 0; ageClass < stages.size(); ++ageClass) {
					const Stage& stage = stages[ageClass];
					if (patch.shown->standsByClass[ageClass] == 0 || stage.paintedArea <= 0.0) {
						continue;
					}
					const double share =
						static_cast<double>(patch.shown->standsByClass[ageClass]) / static_cast<double>(patch.shown->stands);
					const double cover =
						std::min(1.0, stage.paintedArea / static_cast<double>(stage.variants.size()) / (standMeters * standMeters));
					const double faded = 1.0 - static_cast<double>(assets::shortFloraAlpha(stage.heightMeters, pixelsPerMeter));
					const double weight = share * cover * faded;
					color += stage.painted / stage.paintedArea * weight;
					hidden += weight;
				}
			}
			if (hidden > 0.0) {
				color /= hidden;
			}
			const glm::vec3 mean(color);
			colors.emplace_back(mean.r, mean.g, mean.b, static_cast<float>(hidden));
		}
		return colors;
	}

	void CropRenderer::draw(const assets::RenderContext& ctx, RenderStats& stats) {
		const world::GroundTurn& onScreen = ctx.frame.ground();
		std::size_t				 left = kBlocksAFrame;
		for (Patch& patch : patches) {
			if (!patch.shown) {
				continue;
			}
			const fields::RowAxes&	  rows = patch.shown->rows;
			const std::vector<Stage>& stages = crops.at(patch.shown->crop).stages;
			const double			  turn = onScreen.footing(rows.frame).turn;
			const auto				  alphaOf = [&](const List& list) {
				   return assets::shortFloraAlpha(stages[list.ageClass].heightMeters, ctx.frame.scale());
			};
			for (Block& block : patch.shown->blocks) {
				if (std::ranges::all_of(block.lists, [&](const List& list) { return alphaOf(list) <= 0.0F; })) {
					continue;
				}
				const auto there = rowsInView(rows, block.middle, block.reachMeters, ctx.frame);
				if (!there ||
					!ctx.drawBound.meets({there->origin.x, there->origin.x, there->origin.y, there->origin.y}, block.reachMeters)) {
					continue;
				}
				// A redraw step at a time, as groundcover: between two a stand leans by less than shows.
				if (onScreen.redrawDue(turn, block.uprightAtTurn)) {
					standUpright(block, onScreen.laidFor(turn), rowRadians(rows));
				}
				// Sorting is slow and a turn moves few stands past another, so the rest wait for the next frames.
				if (block.orderedAtTurn != block.uprightAtTurn && left > 0) {
					putInOrder(block, rowRadians(rows));
					--left;
				}
				for (const List& list : block.lists) {
					const float alpha = alphaOf(list);
					if (alpha <= 0.0F) {
						continue;
					}
					const auto count = static_cast<std::uint32_t>(list.instances.size());
					cedar::Primitives::setBakedAlpha(alpha);
					cedar::Primitives::drawInstanced(
						stages[list.ageClass].variants[list.variant], list.instances.data(), count, there->camera
					);
					stats.entities += count;
				}
			}
		}
		cedar::Primitives::setBakedAlpha(1.0F);
	}

	const std::vector<CropRenderer::Block>& CropRenderer::blocksOf(std::size_t patch) const {
		static const std::vector<Block> kNone;
		return patch < patches.size() && patches[patch].shown ? patches[patch].shown->blocks : kNone;
	}

} // namespace worldview
