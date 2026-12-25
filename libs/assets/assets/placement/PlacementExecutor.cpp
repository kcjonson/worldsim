#include "PlacementExecutor.h"

#include "world/generation/GroveField.h"

#include "assets/AssetRegistry.h"
#include "assets/PlantFields.h"
#include "assets/TreeTraits.h"

#include <assets/placement/WorldDepthSort.h> // meshYExtent, computeAnchorY
#include <cedar/utils/Log.h>
#include <world/chunk/Chunk.h> // Surface, surfaceToString
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkMemory.h>
#include <world/chunk/ChunkSampleResult.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <map>
#include <optional>

namespace assets {

	namespace {

		// Half the mesh's width across the view: for a tree, its crown's radius.
		float crownRadius(const cedar::TessellatedMesh* mesh) {
			if (mesh == nullptr || mesh->vertices.empty()) {
				return 0.0F;
			}
			float minX = mesh->vertices.front().x;
			float maxX = minX;
			for (const auto& v : mesh->vertices) {
				minX = std::min(minX, v.x);
				maxX = std::max(maxX, v.x);
			}
			return 0.5F * (maxX - minX);
		}

		// Which of a candidate's numbers a draw is. Appending a draw keeps every other; renumbering them changes the world.
		enum class Draw : uint64_t {
			TileColumn,
			TileRow,
			Chance,
			ColumnInTile,
			RowInTile,
			ClumpSize,
			ClumpRadius,
			MemberColumn,
			MemberRow,
			Rotation,
			Scale,
			Tint,
			ResourcePool,
		};

		uint64_t drawn(uint64_t candidateKey, Draw draw) {
			return draws::combine(candidateKey, static_cast<uint64_t>(draw));
		}

		// A candidate's number: its sampled tile's, row by row in the def's stride, with its place in a clump in the low
		// bits (0 for a lone candidate and for a clump's first member).
		constexpr uint32_t kMemberBits = 14;
		constexpr int32_t  kMostClumpMembers = int32_t{1} << kMemberBits;

		// One sampled tile of a def in a chunk: the candidate it starts, its key, and the tile its jitter lands on.
		struct Sample {
			uint32_t number = 0;
			uint64_t key = 0;
			int32_t	 localX = 0;
			int32_t	 localY = 0;
		};

		Sample sampleAt(uint64_t chunkSeed, uint64_t defKey, int32_t baseX, int32_t baseY, int32_t stride) {
			const auto	   perRow = static_cast<uint32_t>(world::kChunkSize / stride);
			const uint32_t index = static_cast<uint32_t>(baseY / stride) * perRow + static_cast<uint32_t>(baseX / stride);
			Sample		   sample;
			sample.number = index << kMemberBits;
			sample.key = draws::candidateKey(chunkSeed, defKey, sample.number);
			const auto jitterMost = static_cast<uint32_t>(stride - 1);
			sample.localX = std::min(baseX + static_cast<int32_t>(draws::wholeBetween(drawn(sample.key, Draw::TileColumn), 0, jitterMost)), world::kChunkSize - 1);
			sample.localY = std::min(baseY + static_cast<int32_t>(draws::wholeBetween(drawn(sample.key, Draw::TileRow), 0, jitterMost)), world::kChunkSize - 1);
			return sample;
		}

		// Where in its tile a lone candidate, or a clump's centre, stands.
		glm::dvec2 spotInTile(const Sample& sample) {
			return {
				sample.localX + static_cast<double>(draws::unit(drawn(sample.key, Draw::ColumnInTile))),
				sample.localY + static_cast<double>(draws::unit(drawn(sample.key, Draw::RowInTile))),
			};
		}

		struct Clump {
			int32_t size = 0;
			float	radius = 0.0F;
		};

		Clump clumpOf(const Sample& sample, const BiomePlacement& placement) {
			const int32_t least = std::clamp(placement.clumping.clumpSizeMin, 0, kMostClumpMembers);
			const int32_t most = std::clamp(placement.clumping.clumpSizeMax, 0, kMostClumpMembers);
			return {
				.size = static_cast<int32_t>(draws::wholeBetween(drawn(sample.key, Draw::ClumpSize), static_cast<uint32_t>(least), static_cast<uint32_t>(most))),
				.radius = draws::between(drawn(sample.key, Draw::ClumpRadius), placement.clumping.clumpRadiusMin, placement.clumping.clumpRadiusMax),
			};
		}

		// A clump member's spot, offset from the clump's centre.
		glm::dvec2 memberSpot(uint64_t memberKey, glm::dvec2 center, float radius) {
			return center + glm::dvec2(
								draws::between(drawn(memberKey, Draw::MemberColumn), -radius, radius),
								draws::between(drawn(memberKey, Draw::MemberRow), -radius, radius)
							);
		}

		// The roll of a spot that may start a plant, the chance it has to come under before relationships scale it, itself
		// scaled by the grove field for spaced flora, and the grove value read.
		struct Start {
			float roll = 0.0F;
			float chance = 0.0F;
			float grove = 0.0F;
		};

		// The spots in one chunk where plants may start, and what the ground is at them: the chunk being placed, or a chunk
		// beside it. Placement knows only here that a chunk is tiles in a square.
		class ChunkSpots {
		  public:
			ChunkSpots(const ChunkPlacementContext& placedContext, const PlantFields& plantFields, world::ChunkCoordinate spotsChunk)
				: context(placedContext),
				  fields(plantFields),
				  chunk(spotsChunk),
				  chunkSeed(draws::chunkSeed(spotsChunk, placedContext.worldSeed)) {}

			[[nodiscard]] uint64_t seed() const { return chunkSeed; }

			// Calls `visit` with every spot of a def that starts one to about `stride` metres each way.
			template <typename Visit> void each(uint64_t defKey, int32_t stride, const Visit& visit) const {
				eachBetween(defKey, stride, {0, world::kChunkSize}, {0, world::kChunkSize}, visit);
			}

			// Calls `visit` with at least those that can come within `margin` metres of a box in the chunk's axes.
			template <typename Visit>
			void eachNear(const world::MeterBox& box, double margin, uint64_t defKey, int32_t stride, const Visit& visit) const {
				const glm::dvec2 high = box.low + box.size;
				eachBetween(defKey, stride, spanNear(box.low.x, high.x, stride, margin), spanNear(box.low.y, high.y, stride, margin), visit);
			}

			// As the chunk itself has it, whichever chunk is being placed.
			[[nodiscard]] world::Biome biomeAt(const Sample& sample) const {
				const auto column = static_cast<uint16_t>(sample.localX);
				const auto row = static_cast<uint16_t>(sample.localY);
				return chunk == context.coord ? context.getBiome(column, row) : context.neighborBiome(chunk, column, row);
			}

			// Absent where the roll is too high even with `boost`, the most relationships can lift the chance.
			[[nodiscard]] std::optional<Start> startAt(const BiomePlacement& placement, const Sample& sample, float boost) const {
				Start start{.roll = draws::unit(drawn(sample.key, Draw::Chance)), .chance = placement.spawnChance};
				// Before the noise, which only ever lowers the chance and costs the most of all this
				if (start.roll >= start.chance * boost) {
					return std::nullopt;
				}
				if (placement.distribution == Distribution::Spaced) {
					const PlantFields::Stand stand =
						fields.standAt(world::WorldPoint::fromCorner(context.grid, chunk, glm::dvec2(sample.localX, sample.localY)));
					start.chance *= stand.spawnScale;
					start.grove = stand.grove;
					if (start.roll >= start.chance * boost) {
						return std::nullopt;
					}
				}
				return start;
			}

			// Where a plant at `metersFromCorner` stands, stored to the micrometre; none off the chunk's own ground, where it is
			// the neighbour's to place.
			[[nodiscard]] std::optional<ChunkOffset> own(glm::dvec2 metersFromCorner) const {
				if (world::WorldPoint::fromCorner(context.grid, chunk, metersFromCorner).chunk() != chunk) {
					return std::nullopt;
				}
				return ChunkOffset::fromMeters(metersFromCorner);
			}

			// The next two are for the chunk being placed alone, the only one whose water and land the context has.

			[[nodiscard]] bool isWaterAt(const Sample& sample) const { return context.isWater(middleOf(sample.localX, sample.localY)); }

			// Whether the surface named `surfaceName` lies within `reach` metres each way (at least 1), as far as the chunk
			// goes: water where the polygons hold it, else the painted land.
			[[nodiscard]] bool isSurfaceNear(const Sample& sample, const std::string& surfaceName, float reach) const {
				const int32_t steps = std::max(static_cast<int32_t>(reach), 1);
				const int32_t lastRow = std::min(sample.localY + steps, world::kChunkSize - 1);
				const int32_t lastColumn = std::min(sample.localX + steps, world::kChunkSize - 1);
				for (int32_t row = std::max(sample.localY - steps, 0); row <= lastRow; ++row) {
					for (int32_t column = std::max(sample.localX - steps, 0); column <= lastColumn; ++column) {
						const glm::dvec2	 middle = middleOf(column, row);
						const world::Surface surface = context.isWater(middle) ? world::Surface::Water : context.landSurface(middle);
						if (world::surfaceToString(surface) == surfaceName) {
							return true;
						}
					}
				}
				return false;
			}

		  private:
			// The first sampled tile, and the end, along one axis.
			struct Span {
				int32_t first = 0;
				int32_t end = 0;
			};

			// A spot lies in its tile's stride, give or take a clump's radius, which `margin` counts.
			static Span spanNear(double low, double high, int32_t stride, double margin) {
				const auto first = static_cast<int32_t>(std::floor((low - stride - margin) / stride)) * stride;
				return {std::clamp(first, 0, world::kChunkSize), std::clamp(static_cast<int32_t>(std::ceil(high + margin)), 0, world::kChunkSize)};
			}

			template <typename Visit> void eachBetween(uint64_t defKey, int32_t stride, Span columns, Span rows, const Visit& visit) const {
				for (int32_t row = rows.first; row < rows.end; row += stride) {
					for (int32_t column = columns.first; column < columns.end; column += stride) {
						visit(sampleAt(chunkSeed, defKey, column, row, stride));
					}
				}
			}

			static glm::dvec2 middleOf(int32_t column, int32_t row) { return {column + 0.5, row + 0.5}; }

			const ChunkPlacementContext& context;
			const PlantFields&			 fields;
			world::ChunkCoordinate		 chunk;
			uint64_t					 chunkSeed = 0;
		};

	} // namespace

	namespace draws {

		uint64_t mix(uint64_t value) {
			value += 0x9E3779B97F4A7C15ULL;
			value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
			value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
			return value ^ (value >> 31U);
		}

		uint64_t combine(uint64_t hash, uint64_t value) {
			return mix(hash ^ mix(value));
		}

		uint64_t nameKey(std::string_view name) {
			uint64_t hash = 0xCBF29CE484222325ULL;
			for (const char character : name) {
				hash = (hash ^ static_cast<uint8_t>(character)) * 0x100000001B3ULL;
			}
			return mix(hash);
		}

		uint64_t chunkSeed(world::ChunkCoordinate chunk, uint64_t worldSeed) {
			const uint64_t key = chunk.key();
			return combine(combine(combine(worldSeed, 0), key >> 32U), static_cast<uint32_t>(key));
		}

		uint64_t candidateKey(uint64_t chunkSeed, uint64_t defKey, uint32_t candidate) {
			return combine(combine(chunkSeed, defKey), candidate);
		}

		float unit(uint64_t bits) {
			return static_cast<float>(bits >> 40U) * 0x1p-24F;
		}

		float between(uint64_t bits, float low, float high) {
			return low + (high - low) * unit(bits);
		}

		uint32_t wholeBetween(uint64_t bits, uint32_t low, uint32_t high) {
			if (high <= low) {
				return low;
			}
			const uint64_t span = static_cast<uint64_t>(high - low) + 1U;
			return low + static_cast<uint32_t>(((bits >> 32U) * span) >> 32U);
		}

	} // namespace draws

	PlacementExecutor::PlacementExecutor(const AssetRegistry& registry)
		: m_registry(registry) {}

	void PlacementExecutor::initialize() {
		buildDependencyGraph();
		m_initialized = true;
		LOG_DEBUG(Engine, "PlacementExecutor initialized with %zu entity types in spawn order", m_spawnOrder.size());
	}

	void PlacementExecutor::buildDependencyGraph() {
		m_dependencyGraph.clear();
		m_spawnOrder.clear();

		// The graph walks its defs by name, so the spawn order, and with it what the relationships and crown spacing
		// read, is the same whatever order assets load in and with every standard library.
		for (const auto& defName : m_registry.getDefinitionNames()) {
			const auto* def = m_registry.getDefinition(defName);
			if (def == nullptr) {
				continue;
			}

			// Only add to graph if it has biome placement rules
			if (def->placement.biomes.empty()) {
				continue;
			}

			m_dependencyGraph.addNode(defName);

			// Add dependencies from "requires" relationships
			for (const auto& rel : def->placement.relationships) {
				if (rel.kind != RelationshipKind::Requires) {
					continue;
				}

				// Add edges based on target type
				switch (rel.target.type) {
					case EntityRef::Type::DefName:
						m_dependencyGraph.addDependency(defName, rel.target.value);
						break;

					case EntityRef::Type::Group: {
						// Add dependency on all members of the group
						for (const auto& member : m_registry.getGroupMembers(rel.target.value)) {
							m_dependencyGraph.addDependency(defName, member);
						}
						break;
					}

					case EntityRef::Type::Same:
						// Self-reference doesn't create a dependency
						// (we can spawn more of the same type after initial spawn)
						break;
				}
			}
		}

		// Get topological spawn order
		try {
			m_spawnOrder = m_dependencyGraph.getSpawnOrder();
		} catch (const CyclicDependencyError& e) {
			LOG_ERROR(Engine, "Cyclic dependency in entity placement: %s", e.what());
			m_spawnOrder.clear();
		}
	}

	ChunkPlacementResult
	PlacementExecutor::processChunk(const ChunkPlacementContext& context) {
		ChunkPlacementResult result;
		result.coord = context.coord;

		if (!m_initialized) {
			LOG_WARNING(Engine, "PlacementExecutor::processChunk called before initialize()");
			return result;
		}

		AsyncChunkPlacementResult placed = computeChunkEntities(context);
		result.entities = placed.entities;
		result.entitiesPlaced = placed.entitiesPlaced;
		storeChunkResult(std::move(placed));

		LOG_DEBUG(
			Engine,
			"PlacementExecutor: chunk %s - %zu entities",
			world::chunkText(context.coord).c_str(),
			result.entitiesPlaced
		);
		return result;
	}

	std::vector<PlacementExecutor::ResolvedRelationship> PlacementExecutor::resolveRelationships(const AssetDefinition& def) const {
		std::vector<ResolvedRelationship> resolved;
		resolved.reserve(def.placement.relationships.size());
		for (const PlacementRelationship& relationship : def.placement.relationships) {
			ResolvedRelationship entry;
			entry.kind = relationship.kind;
			entry.distance = relationship.distance;
			entry.factor = relationship.kind == RelationshipKind::Affinity	 ? relationship.strength
						   : relationship.kind == RelationshipKind::Avoids ? relationship.penalty
																			 : 1.0F;
			switch (relationship.target.type) {
				case EntityRef::Type::DefName:
					entry.targets.insert(relationship.target.value);
					break;
				case EntityRef::Type::Group: {
					const std::vector<std::string> members = m_registry.getGroupMembers(relationship.target.value);
					entry.targets.insert(members.begin(), members.end());
					break;
				}
				case EntityRef::Type::Same:
					entry.targets.insert(def.defName);
					break;
			}
			resolved.push_back(std::move(entry));
		}
		return resolved;
	}

	float PlacementExecutor::mostBoost(const std::vector<ResolvedRelationship>& relationships) {
		float boost = 1.0F;
		for (const ResolvedRelationship& relationship : relationships) {
			if (relationship.kind == RelationshipKind::Affinity && relationship.factor > 1.0F) {
				boost *= relationship.factor;
			}
		}
		return boost;
	}

	std::vector<PlacementExecutor::BorderStrip> PlacementExecutor::borderCandidates(const ChunkPlacementContext& context, const PlantFields& fields) const {
		std::vector<BorderStrip> border;

		// The farthest a relationship reaches each def it names from, by name so the candidates are filed in one order
		std::map<std::string, float> reachByDef;
		for (const std::string& defName : m_spawnOrder) {
			const AssetDefinition* def = m_registry.getDefinition(defName);
			if (def == nullptr) {
				continue;
			}
			for (const ResolvedRelationship& relationship : resolveRelationships(*def)) {
				for (const std::string& target : relationship.targets) {
					float& reach = reachByDef[target];
					reach = std::max(reach, relationship.distance);
				}
			}
		}
		if (reachByDef.empty()) {
			return border;
		}

		struct Neighbor {
			world::ChunkCoordinate chunk;
			ChunkSpots			   spots;
			world::MeterBox		   thisChunk; // in the neighbour's axes
		};
		std::vector<Neighbor> neighbors;
		for (const world::ChunkCoordinate& chunk : context.grid.neighbors(context.coord)) {
			neighbors.push_back({
				.chunk = chunk,
				.spots = ChunkSpots(context, fields, chunk),
				.thisChunk = context.grid.boxRound(context.coord, chunk),
			});
			border.push_back({.neighbor = chunk, .ground = context.grid.boxRound(chunk, context.coord), .candidates = SpatialIndex{}});
		}

		for (const auto& [defName, reach] : reachByDef) {
			const AssetDefinition* def = m_registry.getDefinition(defName);
			if (def == nullptr || def->placement.biomes.empty() || reach <= 0.0F) {
				continue;
			}
			const uint64_t defKey = draws::nameKey(defName);
			const int32_t  stride = def->placement.samplePitch;
			// The neighbour's chance is scaled by what is near each candidate there, which this chunk can't see, so the
			// roll takes the most it can be scaled to
			const float boost = mostBoost(resolveRelationships(*def));
			float		clumpReach = 0.0F;
			for (const BiomePlacement& placement : def->placement.biomes) {
				if (placement.distribution == Distribution::Clumped) {
					clumpReach = std::max(clumpReach, placement.clumping.clumpRadiusMax);
				}
			}
			const double margin = static_cast<double>(reach) + clumpReach + 1.0;

			for (std::size_t index = 0; index < neighbors.size(); ++index) {
				const Neighbor& neighbor = neighbors[index];

				// Files a spot of the neighbour's, in its frame, when it is the neighbour's to place and within reach of
				// this chunk's ground
				auto file = [&](glm::dvec2 inNeighbor, uint32_t number) {
					const std::optional<ChunkOffset> offset = neighbor.spots.own(inNeighbor);
					if (!offset) {
						return;
					}
					const world::WorldPoint at = world::WorldPoint::fromCorner(context.grid, neighbor.chunk, offset->meters());
					if (context.grid.metersToChunk(context.coord, at) > static_cast<double>(reach)) {
						return;
					}
					PlacedEntity candidate;
					candidate.defName = defName;
					candidate.offset = *offset;
					candidate.candidate = number;
					border[index].candidates.insert(candidate);
				};

				neighbor.spots.eachNear(neighbor.thisChunk, margin, defKey, stride, [&](const Sample& sample) {
					const BiomePlacement* placement = def->placement.findBiome(world::biomeToString(neighbor.spots.biomeAt(sample)));
					if (placement == nullptr) {
						return;
					}
					if (!neighbor.spots.startAt(*placement, sample, boost)) {
						return;
					}
					const glm::dvec2 spot = spotInTile(sample);
					if (placement->distribution != Distribution::Clumped) {
						file(spot, sample.number);
						return;
					}
					const Clump clump = clumpOf(sample, *placement);
					for (int32_t member = 0; member < clump.size; ++member) {
						const uint32_t number = sample.number | static_cast<uint32_t>(member);
						file(memberSpot(draws::candidateKey(neighbor.spots.seed(), defKey, number), spot, clump.radius), number);
					}
				});
			}
		}
		std::erase_if(border, [](const BorderStrip& strip) { return strip.candidates.size() == 0; });
		return border;
	}

	void PlacementExecutor::placeEntityType(
		const std::string&				defName,
		const ChunkPlacementContext&	context,
		const PlantFields&				fields,
		SpatialIndex&					chunkIndex,
		const std::vector<BorderStrip>& border,
		CrownRadii&						crowns,
		std::vector<PlacedEntity>&		outEntities
	) const {
		const auto* def = m_registry.getDefinition(defName);
		if (def == nullptr) {
			return;
		}

		// Resolve this def's 2.5D depth-sort inputs once per type and template, not per
		// placed instance and not per frame in WorldDepthGather: whether the def routes
		// tall (one answer for every instance, D9), and per template the id the renderers
		// key by and its local-Y extent for the anchor. The registry is mutex-guarded and
		// builds outside its lock, so this is safe on the placement worker.
		AssetRegistry& registry = AssetRegistry::Get();
		const bool	   isTall = registry.isTallDef(defName);
		struct ResolvedTemplate {
			uint32_t			id = 0;
			assets::MeshYExtent extent;
			bool				resolved = false;
		};
		// One slot per (age class, variant), indexed by the class's first slot plus the variant.
		std::vector<uint32_t> classFirstSlot(std::max<size_t>(def->ageClasses.size(), 1), 0);
		size_t				  slotCount = def->ageClasses.empty() ? std::max<uint32_t>(def->variantCount, 1U) : 0;
		for (size_t a = 0; a < def->ageClasses.size(); ++a) {
			classFirstSlot[a] = static_cast<uint32_t>(slotCount);
			slotCount += def->ageClasses[a].variants;
		}
		std::vector<ResolvedTemplate> templates(slotCount);

		const uint64_t defKey = draws::nameKey(defName);

		// Stamp a candidate's traits and template from where it stands (drawing nothing), so spacing can read its crown
		// before anything else is drawn for it.
		auto resolve = [&](PlacedEntity& entity) -> const ResolvedTemplate& {
			entity.traits = computeTreeTraits(*def, context.grid, entity.point(context.grid, context.coord), context.worldSeed);
			ResolvedTemplate& tmpl = templates[classFirstSlot[entity.traits.ageClass] + entity.traits.variant];
			if (!tmpl.resolved) {
				tmpl.id = registry.templateId(defName, entity.traits);
				const cedar::TessellatedMesh* mesh = registry.getTemplate(tmpl.id);
				tmpl.extent = assets::meshYExtent(mesh);
				tmpl.resolved = true;
				if (def->placement.crownSpacing > 0.0F && tmpl.id != 0) {
					const float radius = crownRadius(mesh);
					crowns.byTemplate[tmpl.id] = radius;
					crowns.largest = std::max(crowns.largest, radius);
				}
			}
			entity.templateId = tmpl.id;
			return tmpl;
		};

		// Whether a crown-spaced candidate stands too close to a crown-spaced instance already
		// in the chunk (PlacementParams::crownSpacing), with the spacing scaled by `tighten`.
		auto crowded = [&](const PlacedEntity& candidate, float tighten) {
			const auto found = crowns.byTemplate.find(candidate.templateId);
			if (found == crowns.byTemplate.end() || found->second <= 0.0F) {
				return false;
			}
			const float r = found->second;
			const float k = def->placement.crownSpacing * tighten;
			const glm::dvec2 at = candidate.offset.meters();
			for (const PlacedEntity* other : chunkIndex.queryRadius(at, k * (r + crowns.largest))) {
				const auto otherCrown = crowns.byTemplate.find(other->templateId);
				if (otherCrown == crowns.byTemplate.end() || otherCrown->second <= 0.0F) {
					continue;
				}
				const float		small = std::min(r, otherCrown->second);
				const float		large = std::max(r, otherCrown->second);
				const float		need = k * (r + otherCrown->second) * (0.5F + 0.5F * small / large);
				const glm::vec2 d(other->offset.meters() - at);
				if (d.x * d.x + d.y * d.y < need * need) {
					return true;
				}
			}
			return false;
		};

		// The candidate's own look: turn, scale, and brightness. A turn only for assets that opt in (ground
		// scatter); trees, grass, and other standing billboards stay upright.
		auto drawLook = [&](PlacedEntity& entity, uint64_t key) {
			entity.rotation = draws::between(drawn(key, Draw::Rotation), -def->maxRandomRotation, def->maxRandomRotation);
			entity.scale = draws::between(drawn(key, Draw::Scale), def->placement.scale.min, def->placement.scale.max);
			const float brightness = 0.9F + draws::between(drawn(key, Draw::Tint), -0.08F, 0.08F);
			entity.colorTint = glm::vec4(brightness, brightness, brightness, 1.0F);
		};

		// Stamp a placed instance's depth attributes, then file it in the chunk index and the result list.
		// anchorRise + isTallOccluder then ride along on the frozen index copies for the gather to read directly.
		auto record = [&](PlacedEntity& entity, const ResolvedTemplate& tmpl) {
			entity.anchorRise = assets::computeAnchorY(
				0.0F, assets::anchorLocalY(def, entity.traits.ageClass, tmpl.extent, entity.rotation), entity.scale
			);
			entity.isTallOccluder = isTall;
			chunkIndex.insert(entity);
			outEntities.push_back(entity);
		};

		// Relationships multiply the spawn chance (entity-placement-system.md): an unmet requirement makes it 0, a
		// nearby target of an affinity or an avoidance scales it by the strength or penalty. They read what the chunk
		// has placed so far and the neighbours' candidates in the border strip, each in its own chunk's frame.
		const std::vector<ResolvedRelationship> relationships = resolveRelationships(*def);
		const float								boost = mostBoost(relationships);
		auto modifierAt = [&](glm::dvec2 inChunk) {
			float modifier = 1.0F;
			for (const ResolvedRelationship& relationship : relationships) {
				const bool nearby = chunkIndex.hasNearbyGroup(inChunk, relationship.distance, relationship.targets) ||
									std::ranges::any_of(border, [&](const BorderStrip& strip) {
										// A millimetre over, for the float test the index makes
										if (!strip.ground.isWithin(static_cast<double>(relationship.distance) + 0.001, inChunk)) {
											return false;
										}
										const world::WorldPoint at = world::WorldPoint::fromCorner(context.grid, context.coord, inChunk);
										return strip.candidates.hasNearbyGroup(
											context.grid.metersFromCorner(strip.neighbor, at), relationship.distance, relationship.targets
										);
									});
				if (relationship.kind == RelationshipKind::Requires) {
					if (!nearby) {
						return 0.0F;
					}
				} else if (nearby) {
					modifier *= relationship.factor;
				}
			}
			return modifier;
		};

		const ChunkSpots spots(context, fields, context.coord);

		// An instance stands on the chunk's own ground, and never in water.
		auto placeable = [&](glm::dvec2 inChunk) -> std::optional<ChunkOffset> {
			const std::optional<ChunkOffset> offset = spots.own(inChunk);
			if (!offset || context.isWater(offset->meters())) {
				return std::nullopt;
			}
			return offset;
		};

		// Spawn-point stride: one jittered tile per samplePitch-sized block. At the default 4 a
		// 512x512 chunk tries (512/4)^2 = 16,384 tiles, down from 262K, while keeping coverage.
		const int32_t stride = def->placement.samplePitch;

		spots.each(defKey, stride, [&](const Sample& sample) {
			// Find placement config for this biome
			const BiomePlacement* bp = def->placement.findBiome(world::biomeToString(spots.biomeAt(sample)));
			if (bp == nullptr) {
				return; // This entity doesn't spawn in this biome
			}

			// Skip water - entities should not spawn in it
			if (spots.isWaterAt(sample)) {
				return;
			}

			// Surface proximity ("near Mud" etc)
			if (!bp->nearTileType.empty() && !spots.isSurfaceNear(sample, bp->nearTileType, bp->nearDistance)) {
				return;
			}

			// Roll for spawn. Spaced flora (trees) sample the grove field: its low tail
			// thins out into open glades here (via spawn chance), rising to stand cores, and
			// the gap field opens small gaps inside stands; its high tail tightens spacing
			// into denser thickets below (via minDistance). Relationships scale the chance
			// where the candidate stands; no relationship can lift it past mostBoost.
			const std::optional<Start> start = spots.startAt(*bp, sample, boost);
			if (!start) {
				return;
			}
			const glm::dvec2 spot = spotInTile(sample);

			switch (bp->distribution) {
				case Distribution::Clumped: {
					// The clump's relationships are read at its centre, so its own members never thin it
					if (start->roll >= start->chance * modifierAt(spot)) {
						break;
					}
					const Clump clump = clumpOf(sample, *bp);
					for (int32_t member = 0; member < clump.size; ++member) {
						const uint32_t	 number = sample.number | static_cast<uint32_t>(member);
						const uint64_t	 memberKey = draws::candidateKey(spots.seed(), defKey, number);
						const std::optional<ChunkOffset> offset = placeable(memberSpot(memberKey, spot, clump.radius));
						if (!offset) {
							continue;
						}
						PlacedEntity entity;
						entity.defName = defName;
						entity.offset = *offset;
						entity.candidate = number;
						// A member stands only where a requirement holds
						if (modifierAt(offset->meters()) <= 0.0F) {
							continue;
						}
						drawLook(entity, memberKey);
						record(entity, resolve(entity));
					}
					break;
				}

				case Distribution::Spaced: {
					// Poisson-style spacing: a single candidate per sampled tile,
					// rejected if another of the same type already sits within
					// minDistance.
					const std::optional<ChunkOffset> offset = placeable(spot);
					if (!offset) {
						break;
					}

					// Enforce minimum spacing against already-placed instances of this
					// type in the chunk, and crown spacing against every crown-spaced
					// instance of any type (makes a "spaced" stand pack to a natural canopy
					// instead of random clumps). In thicket cores (grove field high tail)
					// both tighten so small patches read denser than the forest.
					const float tighten = 1.0F - world::grove::kThicketTighten * world::grove::thicketWeight(start->grove);
					const float effMinDist = bp->spacing.minDistance * tighten;
					PlacedEntity entity;
					entity.defName = defName;
					entity.offset = *offset;
					entity.candidate = sample.number;
					if (effMinDist > 0.0F && chunkIndex.hasNearby(offset->meters(), effMinDist, defName)) {
						break;
					}
					const ResolvedTemplate& tmpl = resolve(entity);
					if (crowded(entity, tighten)) {
						break;
					}
					if (start->roll >= start->chance * modifierAt(offset->meters())) {
						break;
					}
					drawLook(entity, sample.key);
					record(entity, tmpl);
					break;
				}

				case Distribution::Uniform:
				default: {
					// Single entity at random position within tile
					const std::optional<ChunkOffset> offset = placeable(spot);
					if (!offset) {
						break;
					}
					PlacedEntity entity;
					entity.defName = defName;
					entity.offset = *offset;
					entity.candidate = sample.number;
					if (start->roll >= start->chance * modifierAt(offset->meters())) {
						break;
					}
					drawLook(entity, sample.key);
					record(entity, resolve(entity));
					break;
				}
			}
		});
	}

	const SpatialIndex* PlacementExecutor::getChunkIndex(world::ChunkCoordinate coord) const {
		auto it = m_chunkIndices.find(coord);
		if (it != m_chunkIndices.end()) {
			return &it->second;
		}
		return nullptr;
	}

	PlacementExecutor::PlacedChunkMemory PlacementExecutor::placedChunkMemory(world::ChunkCoordinate chunk) const {
		PlacedChunkMemory memory;
		if (const SpatialIndex* index = getChunkIndex(chunk)) {
			memory.index = index->memoryBytes();
			memory.index.cells += world::hashNodeBytes<decltype(m_chunkIndices)>();
		}
		if (m_staticEdits.contains(chunk)) {
			memory.records += world::hashNodeBytes<decltype(m_staticEdits)>();
		}
		{
			const std::lock_guard lock(removedEntitiesMutex);
			if (const auto removed = removedEntities.find(chunk); removed != removedEntities.end()) {
				memory.records += world::hashNodeBytes<decltype(removedEntities)>() + world::hashTableBytes(removed->second);
			}
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			if (const auto marks = drawnMarks.find(chunk); marks != drawnMarks.end()) {
				memory.records += world::hashNodeBytes<decltype(drawnMarks)>() + world::hashTableBytes(marks->second);
				for (const auto& [key, kind] : marks->second) {
					memory.records += world::stringHeapBytes(kind);
				}
			}
		}
		for (const auto& [key, readyAt] : m_regrowthReadyAt) {
			if (key.chunk == chunk) {
				memory.records += world::hashNodeBytes<decltype(m_regrowthReadyAt)>();
			}
		}
		for (const auto& [key, count] : m_resourceCounts) {
			if (key.chunk == chunk) {
				memory.records += world::hashNodeBytes<decltype(m_resourceCounts)>();
			}
		}
		return memory;
	}

	std::vector<world::ChunkCoordinate> PlacementExecutor::recordedChunks() const {
		std::unordered_set<world::ChunkCoordinate> chunks;
		for (const auto& [chunk, edits] : m_staticEdits) {
			chunks.insert(chunk);
		}
		{
			const std::lock_guard lock(removedEntitiesMutex);
			for (const auto& [chunk, keys] : removedEntities) {
				chunks.insert(chunk);
			}
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			for (const auto& [chunk, marks] : drawnMarks) {
				chunks.insert(chunk);
			}
		}
		for (const auto& [key, readyAt] : m_regrowthReadyAt) {
			chunks.insert(key.chunk);
		}
		for (const auto& [key, count] : m_resourceCounts) {
			chunks.insert(key.chunk);
		}
		return {chunks.begin(), chunks.end()};
	}

	const world::WorldGrid& PlacementExecutor::placedGrid() const {
		assert(m_grid && "a chunk is stored");
		return *m_grid;
	}

	std::vector<PlacementExecutor::PlacedHit> PlacementExecutor::placedNear(world::WorldPoint center, float radius) const {
		std::vector<PlacedHit> hits;
		if (!m_grid) {
			return hits;
		}
		std::vector<world::ChunkCoordinate> chunks;
		m_grid->chunksNear(center, radius, chunks);
		for (const world::ChunkCoordinate& chunk : chunks) {
			if (const SpatialIndex* index = getChunkIndex(chunk)) {
				for (const PlacedEntity* entity : index->queryRadius(m_grid->metersFromCorner(chunk, center), radius)) {
					hits.push_back({chunk, entity, entity->point(*m_grid, chunk)});
				}
			}
		}
		return hits;
	}

	std::vector<PlacementExecutor::PlacedHit> PlacementExecutor::placedIn(world::WorldPoint low, glm::vec2 size) const {
		std::vector<PlacedHit> hits;
		if (!m_grid) {
			return hits;
		}
		for (const world::ChunkCoordinate& chunk : m_grid->chunksCovering(low, size)) {
			addPlacedIn(chunk, low, size, hits);
		}
		return hits;
	}

	std::vector<PlacementExecutor::PlacedHit>
	PlacementExecutor::placedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size) const {
		std::vector<PlacedHit> hits;
		addPlacedIn(chunk, low, size, hits);
		return hits;
	}

	void PlacementExecutor::addPlacedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size, std::vector<PlacedHit>& hits) const {
		const SpatialIndex* index = getChunkIndex(chunk);
		if (index == nullptr) {
			return;
		}
		const world::BoxInChunk box = m_grid->boxInChunk(chunk, low, size);
		for (const PlacedEntity* entity : index->queryBox(box.around.low, glm::vec2(box.around.size))) {
			if (box.isTurned && !box.holds(entity->offset.meters())) {
				continue;
			}
			hits.push_back({chunk, entity, entity->point(*m_grid, chunk)});
		}
	}

	void PlacementExecutor::unloadChunk(world::ChunkCoordinate coord) {
		m_chunkIndices.erase(coord);
		m_staticEdits.erase(coord);
		++m_indexRevision;
	}

	const PlacementExecutor::StaticEdits* PlacementExecutor::staticEdits(world::ChunkCoordinate coord) const {
		const auto it = m_staticEdits.find(coord);
		return it != m_staticEdits.end() ? &it->second : nullptr;
	}

	AsyncChunkPlacementResult
	PlacementExecutor::computeChunkEntities(const ChunkPlacementContext& context) const {
		AsyncChunkPlacementResult result{.grid = context.grid};
		result.coord = context.coord;
		result.worldSeed = context.worldSeed;

		if (!m_initialized) {
			LOG_WARNING(Engine, "PlacementExecutor::computeChunkEntities called before initialize()");
			return result;
		}

		// Create local spatial index (not stored in m_chunkIndices yet)
		result.spatialIndex.clear();

		const PlantFields			   fields(context.grid, context.worldSeed);
		const std::vector<BorderStrip> border = borderCandidates(context, fields);

		// Process entity types in dependency order
		CrownRadii crowns;
		for (const auto& defName : m_spawnOrder) {
			placeEntityType(defName, context, fields, result.spatialIndex, border, crowns, result.entities);
		}

		// After every roll, so what stands in the rest of the chunk does not depend on what was removed
		dropRemovedEntities(result);
		drawMarkedEntities(result);

		result.entitiesPlaced = result.entities.size();
		return result;
	}

	void PlacementExecutor::dropRemovedEntities(AsyncChunkPlacementResult& result) const {
		// Copied out so the main thread never waits on a worker going through a chunk's entities
		RemovedEntityKeys removed;
		{
			const std::lock_guard lock(removedEntitiesMutex);
			const auto			  found = removedEntities.find(result.coord);
			if (found == removedEntities.end()) {
				return;
			}
			removed = found->second;
		}
		// Entities arrive def by def, so the id is looked up once a def, not once an entity
		std::string defName;
		uint32_t	defNameId = 0;
		const size_t placed = result.entities.size();
		std::erase_if(result.entities, [&](const PlacedEntity& entity) {
			if (entity.defName != defName) {
				defName = entity.defName;
				defNameId = m_registry.getDefNameId(defName);
			}
			return removed.contains({entity.candidate, defNameId});
		});
		if (result.entities.size() == placed) {
			return;
		}
		// Filed again from the list, so the index drops exactly the removed candidates, whatever stands within a
		// millimetre of them
		SpatialIndex kept;
		for (const PlacedEntity& entity : result.entities) {
			kept.insert(entity);
		}
		result.spatialIndex = std::move(kept);
	}

	void PlacementExecutor::drawMarkedEntities(AsyncChunkPlacementResult& result) const {
		DrawnMarks marks;
		{
			const std::lock_guard lock(drawnMarksMutex);
			result.drawnMarksVersion = drawnMarksVersion;
			const auto found = drawnMarks.find(result.coord);
			if (found == drawnMarks.end()) {
				return;
			}
			marks = found->second;
		}
		AssetRegistry& registry = AssetRegistry::Get();
		for (PlacedEntity& entity : result.entities) {
			const auto marked = marks.find({entity.offset, m_registry.getDefNameId(entity.defName)});
			if (marked == marks.end()) {
				continue;
			}
			entity.templateId = registry.templateId(entity.defName, entity.traits, marked->second);
			result.spatialIndex.setTemplateId(entity.offset, entity.defName, entity.templateId);
			result.markedEntities.emplace_back(entity.offset, entity.defName);
		}
	}

	void PlacementExecutor::drawWithMark(world::ChunkCoordinate chunk, ChunkOffset offset, const std::string& defName, std::string_view kind) {
		const auto indexIt = m_chunkIndices.find(chunk);
		if (indexIt == m_chunkIndices.end()) {
			return;
		}
		const PlacedEntity* entity = indexIt->second.at(offset, defName);
		if (entity == nullptr) {
			return;
		}
		const uint32_t templateId = AssetRegistry::Get().templateId(defName, entity->traits, kind);
		if (templateId == entity->templateId) {
			return;
		}
		if (!entity->isTallOccluder) {
			++m_staticEdits[chunk].baked[static_cast<size_t>(subChunkIndexOf(entity->offset.meters()))];
		}
		indexIt->second.setTemplateId(offset, defName, templateId);
		++m_indexRevision;
	}

	PlacementExecutor::MarkedEntityKey PlacementExecutor::markedEntityKey(world::WorldPoint point, const std::string& defName) const {
		const world::ChunkCoordinate chunk = point.chunk();
		ChunkOffset					 offset = ChunkOffset::of(point);
		if (const SpatialIndex* index = getChunkIndex(chunk)) {
			if (const PlacedEntity* entity = index->find(m_grid->metersFromCorner(chunk, point), defName)) {
				offset = entity->offset;
			}
		}
		return {offset, m_registry.getDefNameId(defName)};
	}

	void PlacementExecutor::setMark(world::WorldPoint point, const std::string& defName, std::string_view kind) {
		const AssetDefinition* def = m_registry.getDefinition(defName);
		const std::string_view drawn = def != nullptr && def->drawsMark(kind) ? kind : std::string_view{};
		const world::ChunkCoordinate chunk = point.chunk();
		// Keyed by where the roll stood it, as the index holds it when the chunk is placed.
		const MarkedEntityKey key = markedEntityKey(point, defName);
		{
			const std::lock_guard lock(drawnMarksMutex);
			auto&				  chunkMarks = drawnMarks[chunk];
			const auto			  found = chunkMarks.find(key);
			const std::string_view before = found != chunkMarks.end() ? std::string_view(found->second) : std::string_view{};
			if (before == drawn) {
				if (chunkMarks.empty()) {
					drawnMarks.erase(chunk);
				}
				return;
			}
			if (drawn.empty()) {
				chunkMarks.erase(found);
				if (chunkMarks.empty()) {
					drawnMarks.erase(chunk);
				}
			} else {
				chunkMarks[key] = std::string(drawn);
			}
			++drawnMarksVersion;
		}
		drawWithMark(chunk, key.offset, defName, drawn);
	}

	std::string PlacementExecutor::drawnMark(world::WorldPoint point, const std::string& defName) const {
		const MarkedEntityKey key = markedEntityKey(point, defName);
		const std::lock_guard lock(drawnMarksMutex);
		const auto			  chunkMarks = drawnMarks.find(point.chunk());
		if (chunkMarks == drawnMarks.end()) {
			return {};
		}
		const auto found = chunkMarks->second.find(key);
		return found != chunkMarks->second.end() ? found->second : std::string();
	}

	void PlacementExecutor::storeChunkResult(AsyncChunkPlacementResult&& result) {
		// A pool's first roll is a hash of its entity's own candidate key, so it is the same however the chunk's list
		// was built and whatever else in it was removed
		const uint64_t chunkSeed = draws::chunkSeed(result.coord, result.worldSeed);
		for (const auto& entity : result.entities) {
			const auto* def = m_registry.getDefinition(entity.defName);
			if (def != nullptr && def->capabilities.harvestable.has_value()) {
				const auto& harv = def->capabilities.harvestable.value();
				if (harv.totalResourceMin > 0 && harv.totalResourceMax > 0) {
					// Kept only by an entity with no pool yet: one whose chunk is placed again keeps what harvesting left it
					const uint64_t key = draws::candidateKey(chunkSeed, draws::nameKey(entity.defName), entity.candidate);
					const uint32_t rolled = draws::wholeBetween(drawn(key, Draw::ResourcePool), harv.totalResourceMin, harv.totalResourceMax);
					m_resourceCounts.try_emplace(makeEntityStateKey(entity.point(result.grid, result.coord), entity.defName), rolled);
				}
			}
		}

		assert((!m_grid || *m_grid == result.grid) && "every chunk an executor holds is placed in one world");
		m_grid = result.grid;

		// A new index is baked afresh when its chunk is in view, so its edit counts start level with it.
		m_chunkIndices[result.coord] = std::move(result.spatialIndex);
		m_staticEdits.erase(result.coord);
		++m_indexRevision;

		// A mark set or taken off while the chunk was rolled on a worker: draw what it drew marked, and what is marked now,
		// with the marks as they are now.
		std::optional<DrawnMarks> marks;
		{
			const std::lock_guard lock(drawnMarksMutex);
			if (result.drawnMarksVersion != drawnMarksVersion) {
				const auto found = drawnMarks.find(result.coord);
				marks = found != drawnMarks.end() ? found->second : DrawnMarks{};
			}
		}
		if (marks.has_value()) {
			for (const auto& [offset, defName] : result.markedEntities) {
				if (!marks->contains(MarkedEntityKey{offset, m_registry.getDefNameId(defName)})) {
					drawWithMark(result.coord, offset, defName, {});
				}
			}
			for (const auto& [key, kind] : *marks) {
				drawWithMark(result.coord, key.offset, m_registry.getDefName(key.defNameId), kind);
			}
		}
	}

	void PlacementExecutor::clear() {
		m_dependencyGraph.clear();
		m_spawnOrder.clear();
		m_chunkIndices.clear();
		m_grid.reset();
		m_staticEdits.clear();
		++m_indexRevision;
		m_regrowthReadyAt.clear();
		m_regrowthSweepSize = kMinRegrowthSweepSize;
		m_resourceCounts.clear();
		{
			const std::lock_guard lock(removedEntitiesMutex);
			removedEntities.clear();
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			drawnMarks.clear();
			++drawnMarksVersion;
		}
		m_initialized = false;
	}

	PlacementExecutor::EntityStateKey PlacementExecutor::makeEntityStateKey(world::WorldPoint point, const std::string& defName) const {
		return makeEntityStateKey(point, m_registry.getDefNameId(defName));
	}

	PlacementExecutor::EntityStateKey PlacementExecutor::makeEntityStateKey(world::WorldPoint point, uint32_t defNameId) {
		constexpr world::CellSize kStateCellSize = *world::CellSize::fromMillimeters(100);
		return EntityStateKey{
			.chunk = point.chunk(),
			.cellInChunk = world::WorldGrid::active().cellInChunk(point, kStateCellSize),
			.defNameId = defNameId,
		};
	}

	RemovalCursor PlacementExecutor::followRemovals() {
		m_removals.keep();
		RemovalCursor cursor(m_removals.version());
		m_removalReaders.push_back(cursor.read);
		return cursor;
	}

	void PlacementExecutor::forgetReadRemovals() {
		std::erase_if(m_removalReaders, [](const std::weak_ptr<uint64_t>& reader) { return reader.expired(); });
		uint64_t readByAll = m_removals.version();
		for (const std::weak_ptr<uint64_t>& reader : m_removalReaders) {
			readByAll = std::min(readByAll, *reader.lock());
		}
		m_removals.forgetBefore(readByAll);
	}

	bool PlacementExecutor::removeEntity(world::ChunkCoordinate coord, world::WorldPoint point, const std::string& defName) {
		assert(!readingRemovals && "a removal reader's visit removed an entity");
		auto it = m_chunkIndices.find(coord);
		if (it == m_chunkIndices.end()) {
			LOG_WARNING(Engine, "PlacementExecutor::removeEntity: Chunk %s not found", world::chunkText(coord).c_str());
			return false;
		}

		const PlacedEntity* found = it->second.find(m_grid->metersFromCorner(coord, point), defName);
		if (found == nullptr) {
			return false;
		}
		// The log records the stored point: the match allows 1 mm of slack, and the entry is
		// how the nav mesh finds the entity's ring.
		const glm::dvec2		storedInChunk = found->offset.meters();
		const world::WorldPoint stored = found->point(*m_grid, coord);
		const uint32_t			candidate = found->candidate;
		const ChunkOffset		storedOffset = found->offset;
		if (!found->isTallOccluder) {
			const AssetDefinition* def = m_registry.getDefinition(defName);
			StaticEdits&		   edits = m_staticEdits[coord];
			SubRegionCounts&	   counts = def != nullptr && def->role == AssetRole::Groundcover ? edits.groundcover : edits.baked;
			++counts[static_cast<size_t>(subChunkIndexOf(storedInChunk))];
		}
		const uint64_t indexBefore = it->second.membershipVersion();
		it->second.remove(storedInChunk, defName);
		++m_indexRevision;
		forgetEntityState(stored, defName);
		{
			const std::lock_guard lock(removedEntitiesMutex);
			removedEntities[coord].insert({candidate, m_registry.getDefNameId(defName)});
		}
		{
			const std::lock_guard lock(drawnMarksMutex);
			if (const auto chunkMarks = drawnMarks.find(coord);
				chunkMarks != drawnMarks.end() && chunkMarks->second.erase(MarkedEntityKey{storedOffset, m_registry.getDefNameId(defName)}) > 0) {
				if (chunkMarks->second.empty()) {
					drawnMarks.erase(chunkMarks);
				}
				++drawnMarksVersion;
			}
		}
		m_removals.record(
			{.coord = coord, .point = stored, .defName = defName, .indexBefore = indexBefore, .indexAfter = it->second.membershipVersion()}
		);
		forgetReadRemovals();
		LOG_DEBUG(
			Engine,
			"PlacementExecutor: Removed entity %s at (%.3f, %.3f) m in chunk %s",
			defName.c_str(),
			stored.metersFromCorner().x,
			stored.metersFromCorner().y,
			world::chunkText(coord).c_str()
		);
		return true;
	}

	void PlacementExecutor::forgetEntityState(world::WorldPoint point, const std::string& defName) {
		const EntityStateKey key = makeEntityStateKey(point, defName);
		m_regrowthReadyAt.erase(key);
		m_resourceCounts.erase(key);
	}

	void PlacementExecutor::startRegrowth(world::WorldPoint point, uint32_t defNameId, double now, double seconds) {
		if (m_regrowthReadyAt.size() >= m_regrowthSweepSize) {
			std::erase_if(m_regrowthReadyAt, [now](const auto& entry) { return entry.second <= now; });
			m_regrowthSweepSize = std::max(kMinRegrowthSweepSize, 2 * m_regrowthReadyAt.size());
		}
		m_regrowthReadyAt.insert_or_assign(makeEntityStateKey(point, defNameId), now + seconds);
		LOG_DEBUG(
			Engine,
			"PlacementExecutor: %s at (%lld, %lld) mm regrows for %.1fs",
			m_registry.getDefName(defNameId).c_str(),
			static_cast<long long>(point.millimeters().x),
			static_cast<long long>(point.millimeters().y),
			seconds
		);
	}

	std::optional<double> PlacementExecutor::regrowthReadyAt(world::WorldPoint point, uint32_t defNameId, double now) {
		const auto it = m_regrowthReadyAt.find(makeEntityStateKey(point, defNameId));
		if (it == m_regrowthReadyAt.end()) {
			return std::nullopt;
		}
		if (it->second <= now) {
			m_regrowthReadyAt.erase(it);
			return std::nullopt;
		}
		return it->second;
	}

	void PlacementExecutor::initResourceCount(world::WorldPoint point, const std::string& defName, uint32_t count) {
		m_resourceCounts[makeEntityStateKey(point, defName)] = count;
		LOG_DEBUG(
			Engine,
			"PlacementExecutor: Initialized resource count for %s at (%lld, %lld) mm = %u",
			defName.c_str(),
			static_cast<long long>(point.millimeters().x),
			static_cast<long long>(point.millimeters().y),
			count
		);
	}

	std::optional<uint32_t> PlacementExecutor::getResourceCount(world::WorldPoint point, const std::string& defName) const {
		auto it = m_resourceCounts.find(makeEntityStateKey(point, defName));
		if (it != m_resourceCounts.end() && it->second > 0) {
			return it->second;
		}
		return std::nullopt;
	}

	uint32_t PlacementExecutor::decrementResourceCount(world::WorldPoint point, const std::string& defName, uint32_t requested) {
		auto it = m_resourceCounts.find(makeEntityStateKey(point, defName));
		if (it == m_resourceCounts.end()) {
			// No resource tracking for this entity - nothing to withdraw
			return 0;
		}

		const uint32_t removed = std::min(requested, it->second);
		it->second -= removed;

		if (it->second == 0) {
			LOG_DEBUG(
				Engine, "PlacementExecutor: Resource depleted for %s at (%lld, %lld) mm", defName.c_str(),
				static_cast<long long>(point.millimeters().x), static_cast<long long>(point.millimeters().y)
			);
		} else {
			LOG_DEBUG(
				Engine,
				"PlacementExecutor: Withdrew %u from %s at (%lld, %lld) mm, remaining = %u",
				removed,
				defName.c_str(),
				static_cast<long long>(point.millimeters().x),
				static_cast<long long>(point.millimeters().y),
				it->second
			);
		}
		return removed;
	}

} // namespace assets
