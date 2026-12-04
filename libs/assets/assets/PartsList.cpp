#include "assets/PartsList.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace assets {

	namespace {

		/// The check of a part's top drawing, or of one of its faces'.
		const DrawingUseCheck* checkOf(const PartsAsset& asset, uint32_t part, std::optional<uint32_t> face) {
			for (const DrawingUseCheck& check : asset.drawingChecks) {
				const bool sameKind = check.kind == (face.has_value() ? DrawingUseCheck::Kind::Face : DrawingUseCheck::Kind::Top);
				if (sameKind && check.part == std::optional<uint32_t>(part) && check.face == face) {
					return &check;
				}
			}
			return nullptr;
		}

		PartSurfaceRow surface(
			const PartsAsset& asset, uint32_t part, std::optional<uint32_t> face, std::string name, glm::vec2 sizeMeters,
			const std::optional<uint32_t>& drawing, const Foundation::Color& color
		) {
			PartSurfaceRow row{.name = std::move(name), .sizeMeters = sizeMeters, .color = color};
			if (drawing.has_value()) {
				row.art = PartSurfaceRow::Art::Drawn;
				row.file = asset.drawings[*drawing].file;
			} else if (const DrawingUseCheck* check = checkOf(asset, part, face)) {
				row.art = PartSurfaceRow::Art::Refused;
				row.file = check->file;
			}
			return row;
		}

	} // namespace

	std::vector<PartRow> partsList(const PartsAsset& asset) {
		std::vector<PartRow> rows;
		rows.reserve(asset.parts.size());
		for (uint32_t index = 0; index < asset.parts.size(); ++index) {
			const PartDefinition& part = asset.parts[index];
			PartRow&			  row = rows.emplace_back();
			row.part = index;
			row.name = part.name;
			row.footprint = part.authoredFootprint;
			row.sizeMeters = part.boundsMax - part.boundsMin;
			row.bottomMeters = part.bottomMeters;
			row.topMeters = part.topMeters;
			row.flat = part.flat();
			row.outlined = part.outlined;
			row.leftOut = part.footprint.empty();
			for (uint32_t placement = 0; placement < asset.placements.size(); ++placement) {
				const PartPlacement& placed = asset.placements[placement];
				if (placed.part == index) {
					row.placements.push_back(
						{.placement = placement, .offsetMeters = placed.offsetMeters, .turnDegrees = placed.turnRadians * 180.0F / std::numbers::pi_v<float>}
					);
				}
			}
			row.top = surface(asset, index, std::nullopt, "top", row.sizeMeters, part.topDrawing, part.topColor);

			const float height = part.topMeters - part.bottomMeters;
			const bool	rect = part.authoredFootprint.shape == AuthoredFootprint::Shape::Rect && part.faces.size() == kRectFaceNames.size();
			if (rect) {
				for (uint32_t face = 0; face < part.faces.size(); ++face) {
					row.faces.push_back(
						surface(asset, index, face, kRectFaceNames[face], {part.faces[face].lengthMeters, height}, part.faces[face].drawing, part.sideColor)
					);
				}
			} else if (!part.faces.empty()) {
				// A round's faces are one length and take one drawing, so the first stands for them all.
				PartSurfaceRow& faces = row.faces.emplace_back(surface(
					asset, index, 0U, std::to_string(part.faces.size()) + " faces", {part.faces.front().lengthMeters, height}, part.faces.front().drawing,
					part.sideColor
				));
				faces.count = static_cast<uint32_t>(part.faces.size());
			}
		}
		return rows;
	}

	std::optional<PartsPickIdentity> pickIdentity(const std::vector<PartRow>& rows, const PartsListPick& pick) {
		if (pick.part >= rows.size() || !rows[pick.part].canBePicked()) {
			return std::nullopt;
		}
		const PartRow& part = rows[pick.part];
		if (!pick.placement.has_value()) {
			return PartsPickIdentity{.partName = part.name, .place = std::nullopt};
		}
		for (const PartPlacementRow& placement : part.placements) {
			if (placement.placement == *pick.placement) {
				return PartsPickIdentity{
					.partName = part.name, .place = PartsPickIdentity::Place{.offsetMeters = placement.offsetMeters, .turnDegrees = placement.turnDegrees}
				};
			}
		}
		return std::nullopt;
	}

	std::optional<PartsListPick> resolvePick(const std::vector<PartRow>& rows, const PartsPickIdentity& identity) {
		const auto named = std::find_if(rows.begin(), rows.end(), [&identity](const PartRow& row) { return row.name == identity.partName; });
		if (named == rows.end() || !named->canBePicked()) {
			return std::nullopt;
		}
		if (!identity.place.has_value()) {
			return PartsListPick{.part = named->part, .placement = std::nullopt};
		}
		for (const PartPlacementRow& placement : named->placements) {
			if (placement.offsetMeters == identity.place->offsetMeters && placement.turnDegrees == identity.place->turnDegrees) {
				return PartsListPick{.part = named->part, .placement = placement.placement};
			}
		}
		return std::nullopt;
	}

} // namespace assets
