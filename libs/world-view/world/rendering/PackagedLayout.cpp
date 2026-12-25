#include "world/rendering/PackagedLayout.h"

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/TurnQuanta.h>
#include <cedar/utils/Log.h>
#include <core/Vec2i64.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace worldview {

	namespace {

		struct Box {
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};

			void take(const std::vector<glm::vec2>& ring) {
				for (const glm::vec2& point : ring) {
					low = glm::min(low, point);
					high = glm::max(high, point);
				}
			}
			[[nodiscard]] bool empty() const { return low.x >= high.x || low.y >= high.y; }
		};

		/// The ground the crate def covers: all its footprints.
		Box crateGround(const assets::AssetDefinition& crate) {
			Box ground;
			for (const std::vector<glm::vec2>& footprint : crate.parts->placedFootprints) {
				ground.take(footprint);
			}
			return ground;
		}

		/// What is wrong with the crate def, empty for nothing: what readyCratedItems reports at load.
		std::string crateProblem() {
			assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
			const assets::AssetDefinition* crate = registry.getDefinition(kCrateDefName);
			if (crate == nullptr) {
				return std::string("no def named ") + kCrateDefName + ", which every packaged thing is drawn on";
			}
			if (crate->parts == nullptr || registry.templateId(kCrateDefName, {}) == 0) {
				return std::string(kCrateDefName) + " is not a parts def with a template, so nothing packaged can be drawn";
			}
			if (crateGround(*crate).empty()) {
				return std::string(kCrateDefName) + " has no footprint, so nothing can stand on it";
			}
			return {};
		}

		CratedItem lookUp(const std::string& itemDefName) {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			// A crate that cannot be drawn is the load's error (readyCratedItems).
			if (!crateProblem().empty()) {
				return {};
			}
			CratedItem crated;
			crated.crateTemplate = registry.templateId(kCrateDefName, {});
			const assets::AssetDefinition* crate = registry.getDefinition(kCrateDefName);
			// The crate's ground is all its footprints; the room on it is what its parts with height (its posts)
			// leave between them.
			const Box ground = crateGround(*crate);
			Box		  room{.low = ground.low, .high = ground.high};
			const glm::vec2 middle = (ground.low + ground.high) / 2.0F;
			for (size_t placement = 0; placement < crate->parts->placements.size(); ++placement) {
				if (crate->parts->parts[crate->parts->placements[placement].part].flat()) {
					continue;
				}
				Box post;
				post.take(crate->parts->placedFootprints[placement]);
				if (post.empty()) {
					continue;
				}
				const glm::vec2 at = (post.low + post.high) / 2.0F;
				(at.x < middle.x ? room.low.x : room.high.x) = at.x < middle.x ? std::max(room.low.x, post.high.x) : std::min(room.high.x, post.low.x);
				(at.y < middle.y ? room.low.y : room.high.y) = at.y < middle.y ? std::max(room.low.y, post.high.y) : std::min(room.high.y, post.low.y);
			}
			crated.halfExtent = (ground.high - ground.low) / 2.0F;
			crated.heightMeters = assets::partsHeightMeters(*crate->parts);

			const assets::AssetDefinition* item = registry.getDefinition(itemDefName);
			if (item == nullptr || item->parts == nullptr) {
				LOG_WARNING(
					Engine, "The packaged '%s' %s: it is drawn as a crate with nothing on it", itemDefName.c_str(),
					item == nullptr ? "has no def" : "is not a parts def"
				);
				return crated;
			}
			Box stands;
			for (const std::vector<glm::vec2>& footprint : item->parts->placedFootprints) {
				stands.take(footprint);
			}
			if (stands.empty()) {
				return crated;
			}
			const float		height = assets::partsHeightMeters(*item->parts);
			const glm::vec2 roomSize = room.high - room.low - glm::vec2{2.0F * kCrateRoomGapMeters};
			crated.scalePermille = crateFitPermille({stands.high - stands.low, height}, {roomSize, kCrateRoomHeightMeters});
			crated.itemTemplate = registry.scaledPartsTemplate(itemDefName, crated.scalePermille);
			if (crated.itemTemplate == 0) {
				return crated;
			}
			const float scale = static_cast<float>(crated.scalePermille) / 1000.0F;
			// The item stands on the middle of the room, which the crate's pivot need not be.
			crated.itemMiddle = (stands.low + stands.high) / 2.0F * scale - (room.low + room.high) / 2.0F;
			crated.heightMeters = std::max(crated.heightMeters, height * scale);
			return crated;
		}

		glm::vec2 turned(glm::vec2 point, float turnRadians) {
			const float sine = std::sin(turnRadians);
			const float cosine = std::cos(turnRadians);
			return {point.x * cosine - point.y * sine, point.x * sine + point.y * cosine};
		}

	} // namespace

	uint32_t crateFitPermille(glm::vec3 size, glm::vec3 room) {
		float scale = 1.0F;
		for (int axis = 0; axis < 3; ++axis) {
			if (size[axis] > 0.0F) {
				scale = std::min(scale, std::max(room[axis], 0.0F) / size[axis]);
			}
		}
		return static_cast<uint32_t>(std::floor(scale * 1000.0F));
	}

	std::vector<std::string> readyCratedItems() {
		std::vector<std::string> problems;
		if (std::string problem = crateProblem(); !problem.empty()) {
			LOG_ERROR(Engine, "%s", problem.c_str());
			problems.push_back(std::move(problem));
			return problems;
		}
		assets::AssetRegistry&	 registry = assets::AssetRegistry::Get();
		std::vector<std::string> names = registry.getDefinitionNames();
		std::ranges::sort(names);
		for (const std::string& name : names) {
			const assets::AssetDefinition* def = registry.getDefinition(name);
			if (def != nullptr && def->parts != nullptr && def->isPlacedItem()) {
				(void)cratedItem(name);
			}
		}
		return problems;
	}

	const CratedItem& cratedItem(const std::string& itemDefName) {
		static uint64_t									   generation = 0;
		static std::unordered_map<std::string, CratedItem> kept;
		assets::AssetRegistry&							   registry = assets::AssetRegistry::Get();
		if (generation != registry.generation()) {
			kept.clear();
			generation = registry.generation();
		}
		const auto [found, added] = kept.try_emplace(itemDefName);
		if (added) {
			found->second = lookUp(itemDefName);
		}
		return found->second;
	}

	glm::vec2 cratedItemPosition(const CratedItem& crated, glm::vec2 stands, float turnRadians) {
		return stands - turned(crated.itemMiddle, turnRadians);
	}

	bool cratedUnder(const CratedItem& crated, glm::vec2 stands, uint32_t turnQuanta, glm::vec2 point, float restRadians) {
		const auto on = [&](uint32_t templateId, glm::vec2 position) {
			const assets::ItemSilhouette* drawn = templateId != 0 ? assets::AssetRegistry::Get().itemSilhouette(templateId, turnQuanta) : nullptr;
			if (drawn == nullptr || !drawn->silhouette.valid) {
				return false;
			}
			const glm::vec2			local = assets::InstanceTransform(position, restRadians, 1.0F).toLocal(point);
			const geometry::Vec2i64 localMillimeters = geometry::quantize(cedar::Vec2{local.x, local.y});
			return std::ranges::any_of(drawn->silhouette.hitRegion, [&](const auto& ring) {
				return geometry::pointInPolygon(localMillimeters, ring) == geometry::PointInPolygon::Inside;
			});
		};
		return on(crated.itemTemplate, cratedItemPosition(crated, stands, assets::turnRadiansFromQuanta(turnQuanta) + restRadians)) || on(crated.crateTemplate, stands);
	}

	size_t cratedRecordCount(const CratedItem& crated, uint32_t turnQuanta) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		size_t				   count = 0;
		for (const uint32_t templateId : {crated.crateTemplate, crated.itemTemplate}) {
			const assets::ItemLayout* layout = templateId != 0 ? registry.stripLayout(templateId, turnQuanta) : nullptr;
			count += layout != nullptr ? layout->layout.strips.size() : 0;
		}
		return count;
	}

	void cratedRecords(
		const CratedItem& crated, glm::vec2 stands, uint32_t turnQuanta, std::vector<assets::EntitySprite>& into, std::vector<assets::GroundSpan>* spans,
		float restRadians
	) {
		// The generation is read first, so a record is never stamped newer than its layout
		// (DynamicEntityRenderSystem::pushItemStrips).
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const uint64_t		   generation = registry.generation();
		const size_t		   first = into.size();
		const auto			   strips = [&](uint32_t templateId, glm::vec2 position) {
			const assets::ItemLayout* layout = templateId != 0 ? registry.stripLayout(templateId, turnQuanta) : nullptr;
			if (layout == nullptr) {
				return;
			}
			for (uint32_t strip = 0; strip < layout->layout.strips.size(); ++strip) {
				const assets::ItemStrip& cut = layout->layout.strips[strip];
				assets::EntitySprite&	 record = into.emplace_back();
				record.templateId = templateId;
				record.position = position;
				record.rotation = restRadians;
				record.anchorY = assets::computeAnchorY(position.y, cut.anchorLocalY, 1.0F);
				record.itemLayout = layout;
				record.strip = strip;
				record.layoutGeneration = generation;
				if (spans != nullptr && !cut.flat) {
					spans->push_back({.minX = position.x + cut.minX, .maxX = position.x + cut.maxX, .backY = position.y + cut.backLocalY, .frontKey = record.anchorY});
				}
			}
		};
		strips(crated.crateTemplate, stands);
		strips(crated.itemTemplate, cratedItemPosition(crated, stands, assets::turnRadiansFromQuanta(turnQuanta) + restRadians));
		std::stable_sort(into.begin() + static_cast<std::ptrdiff_t>(first), into.end(), [](const assets::EntitySprite& one, const assets::EntitySprite& other) {
			return one.anchorY < other.anchorY;
		});
	}

} // namespace worldview
