// Unit tests for the GL-free core of world-space 2.5D depth sorting: the
// canonical anchorY derivation (bottom-most ground-contact world-Y) and the
// gather's stable ascending merge; the emit step needs a GL context and is
// exercised in-game.

#include "assets/placement/WorldDepthSort.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/ItemView.h"
#include "assets/PartsAsset.test.h"

#include "assets/placement/FloraRouting.h"
#include "assets/placement/RenderContext.h"

#include <cedar/vector/Types.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace assets {
	namespace {

		// Build a template mesh whose local-Y spans [minLocalY, maxLocalY]. Under
		// the art convention +local-Y is toward the ground (south), so maxLocalY is
		// the ground-contact line (trunk base / feet).
		cedar::TessellatedMesh makeMesh(float minLocalY, float maxLocalY) {
			cedar::TessellatedMesh mesh;
			mesh.vertices.emplace_back(-0.5F, minLocalY);
			mesh.vertices.emplace_back(0.5F, minLocalY);
			mesh.vertices.emplace_back(0.0F, maxLocalY);
			return mesh;
		}

		// The landing in a render frame: these tests measure their actors and their expected bounds from it.
		glm::vec2 landingIn(const RenderFrame& frame) {
			return frame.meters(world::test::origin());
		}

		// What the camera's 800 x 600 view shows at 16 px a metre, padded by `margin`, in metres from the landing.
		VisibleBounds visibleFromLanding(const world::WorldCamera& camera, float margin) {
			const RenderFrame	frame(camera, 800, 600, 16.0F);
			const VisibleBounds view = frame.visible(margin);
			const glm::vec2		landing = landingIn(frame);
			return {view.minX - landing.x, view.maxX - landing.x, view.minY - landing.y, view.maxY - landing.y};
		}

	} // namespace

	TEST(WorldDepthSort, MeshYExtentScansVertices) {
		const cedar::TessellatedMesh mesh = makeMesh(-3.0F, 0.5F);
		const MeshYExtent				ext = meshYExtent(&mesh);
		EXPECT_FLOAT_EQ(ext.minY, -3.0F);
		EXPECT_FLOAT_EQ(ext.maxY, 0.5F);
	}

	TEST(WorldDepthSort, MeshYExtentNullOrEmptyIsZero) {
		EXPECT_FLOAT_EQ(meshYExtent(nullptr).maxY, 0.0F);
		const cedar::TessellatedMesh empty;
		EXPECT_FLOAT_EQ(meshYExtent(&empty).minY, 0.0F);
		EXPECT_FLOAT_EQ(meshYExtent(&empty).maxY, 0.0F);
	}

	// Static occluder: anchorY = position.y + templateMaxY * scale (the trunk base
	// in world space, the bottom-most world-Y of the rendered mesh).
	TEST(WorldDepthSort, StaticTreeAnchorIsTrunkBaseWorldY) {
		const cedar::TessellatedMesh tree = makeMesh(-3.0F, 0.5F);
		const MeshYExtent				ext = meshYExtent(&tree);
		const float						positionY = 10.0F;
		const float						scale = 2.0F;
		const float						anchorY = computeAnchorY(positionY, ext.maxY, scale);
		EXPECT_FLOAT_EQ(anchorY, 11.0F); // 10 + 0.5 * 2
	}

	// A colonist is a figure: his key is his origin on the ground, wherever his feet are in their stride, and the
	// point of him nearest the viewer when he lies on the ground.
	TEST(WorldDepthSort, ColonistAnchorIsHisOriginOnTheGround) {
		EXPECT_FLOAT_EQ(figureAnchorY(20.0F, false, 0.3F), 20.0F);
		EXPECT_FLOAT_EQ(figureAnchorY(20.0F, true, 0.9F), 20.9F);
	}

	// Standing beside a low solid, between its back and front edges, with a hand in its columns, he is keyed just
	// after it: he cannot be in it, so the hand is over it. Behind it, in front of it, or clear of its columns, his
	// origin orders him as ever.
	TEST(WorldDepthSort, AFigureBesideALowSolidIsKeyedAfterIt) {
		const std::vector<GroundSpan> bed{{.minX = -1.0F, .maxX = 1.0F, .backY = 9.55F, .frontKey = 10.45F}};
		const float					  after = std::nextafter(10.45F, 11.0F);
		EXPECT_EQ(figureKeyBeside(10.1F, 0.95F, 1.6F, bed), after) << "past its end, a hand over it";
		EXPECT_EQ(figureKeyBeside(10.45F, 0.95F, 1.6F, bed), after) << "on its front edge's line";
		EXPECT_EQ(figureKeyBeside(10.1F, 1.05F, 1.7F, bed), 10.1F) << "clear of its columns";
		EXPECT_EQ(figureKeyBeside(9.5F, 0.95F, 1.6F, bed), 9.5F) << "behind it";
		EXPECT_EQ(figureKeyBeside(10.6F, 0.95F, 1.6F, bed), 10.6F) << "in front of it";

		const std::vector<GroundSpan> two{bed[0], {.minX = 1.2F, .maxX = 2.0F, .backY = 9.8F, .frontKey = 10.9F}};
		EXPECT_EQ(figureKeyBeside(10.1F, 0.95F, 1.6F, two), std::nextafter(10.9F, 11.0F)) << "between two, after the nearer";
	}

	// A def with a footprint anchors at the footprint's lower edge for the instance's age class (a
	// tree's trunk foot), not at the lowest thing it draws (contact shadow, grass); without one, at the
	// mesh's bottom.
	TEST(WorldDepthSort, AnchorFollowsFootprintLowerEdge) {
		AssetDefinition tree;
		tree.ageClasses = {{.name = "sapling", .weight = 0.5F, .variants = 1}, {.name = "mature", .weight = 0.5F, .variants = 1}};
		tree.setCollision(0, {.type = CollisionShapeType::Rect, .offsetMeters = {0.0F, 0.0F}, .halfExtentsMeters = {0.04F, 0.04F}});
		tree.setCollision(1, {.type = CollisionShapeType::Rect, .offsetMeters = {0.0F, 0.05F}, .halfExtentsMeters = {0.1F, 0.1F}});
		const MeshYExtent mesh{.minY = -3.0F, .maxY = 0.6F};
		EXPECT_FLOAT_EQ(anchorLocalY(&tree, 0, mesh, 0.0F), 0.04F);
		EXPECT_FLOAT_EQ(anchorLocalY(&tree, 1, mesh, 0.0F), 0.15F);
		EXPECT_FLOAT_EQ(computeAnchorY(10.0F, anchorLocalY(&tree, 1, mesh, 0.0F), 2.0F), 10.3F);

		const AssetDefinition bush;
		EXPECT_FLOAT_EQ(anchorLocalY(&bush, 0, mesh, 0.0F), 0.6F);
		EXPECT_FLOAT_EQ(anchorLocalY(nullptr, 0, mesh, 0.0F), 0.6F);
	}

	// A simple (SVG) def's mesh and metadata collider are both about its pivot, the drawing's bbox
	// centre. The drawing spans x 0 to 60, y 10 to 100 at 1.5 m, so 1/60 m a unit about (30, 55); the
	// collider, x 10 to 50 and y 40 to 70, has its lower edge 15/60 m below the pivot, and turned a
	// quarter its lower edge is its 20/60 m half width.
	TEST(WorldDepthSort, SimpleDefAnchorsAtItsMetadataColliderAboutThePivot) {
		namespace fs = std::filesystem;
		const test_support::TempFolder temporary("world-depth-sort");
		const fs::path&				   root = temporary.path();
		fs::create_directories(root / "Boulder");
		std::ofstream(root / "Boulder" / "boulder.svg")
			<< "<?xml version=\"1.0\"?><svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 200\" width=\"200\" height=\"200\">"
			   "<metadata><collision><shape type=\"aabb\" min=\"10,40\" max=\"50,70\"/></collision></metadata>"
			   "<path d=\"M0,10 L60,10 L60,100 L0,100 Z\" fill=\"#808080\"/></svg>";
		std::ofstream(root / "Boulder" / "Boulder.xml")
			<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Boulder</defName><assetType>simple</assetType>"
			   "<svgPath>boulder.svg</svgPath><worldHeight>1.5</worldHeight></AssetDef></AssetDefinitions>";

		AssetRegistry& registry = AssetRegistry::Get();
		registry.clearDefinitions();
		registry.loadDefinitionsFromFolder(root.string(), assets::AssetChecks::Game);
		const AssetDefinition* def = registry.getDefinition("Boulder");
		ASSERT_NE(def, nullptr);
		ASSERT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
		const MeshYExtent mesh = meshYExtent(registry.getTemplate("Boulder", {}));
		EXPECT_NEAR(mesh.maxY, 45.0F / 60.0F, 1e-5F);
		EXPECT_NEAR(anchorLocalY(def, 0, mesh, 0.0F), 15.0F / 60.0F, 1e-5F);
		EXPECT_NEAR(anchorLocalY(def, 0, mesh, 3.14159265F / 2.0F), 20.0F / 60.0F, 1e-5F);

		registry.clearDefinitions();
	}

	// Tall or short routing is one answer per def, from its mature variant 0 at its
	// unscaled height (FloraRouting.h). These pin the rule the bake and the sort share.
	TEST(WorldDepthSort, RoutesTallFromMatureHeight) {
		const cedar::TessellatedMesh tree = makeMesh(-3.0F, 0.5F); // 3.5 m
		const MeshYExtent				treeExt = meshYExtent(&tree);
		EXPECT_TRUE(routesTall(treeExt.maxY - treeExt.minY, /*isGroundcover=*/false));

		const cedar::TessellatedMesh flora = makeMesh(-0.3F, 0.1F); // 0.4 m
		const MeshYExtent				floraExt = meshYExtent(&flora);
		EXPECT_FALSE(routesTall(floraExt.maxY - floraExt.minY, /*isGroundcover=*/false));
	}

	// Exactly at the threshold counts as tall.
	TEST(WorldDepthSort, RoutesTallThresholdIsInclusive) {
		EXPECT_TRUE(routesTall(kShortFloraMaxHeight, /*isGroundcover=*/false));
	}

	// Groundcover is never a tall occluder even when its mesh clears the threshold:
	// it renders on the instanced path, so it must stay out of the sorted stream.
	TEST(WorldDepthSort, RoutesTallNeverForGroundcover) {
		EXPECT_FALSE(routesTall(3.5F, /*isGroundcover=*/true));
	}

	// The gather's padding: the largest template reach, never under the 2 m every path had before
	// reach-based margins, so a wide short template still gathers with no tall one loaded.
	TEST(WorldDepthSort, VisibleBoundsPadByAtLeastTwoMetersAndByAWiderReach) {
		world::WorldCamera camera;
		camera.setCenter(world::test::origin());
		const VisibleBounds		 base  = visibleFromLanding(camera, 0.0F);
		const auto				 padOf = [&](float reachMeters) {
			 const VisibleBounds vis = visibleFromLanding(camera, entityCullMarginMeters(reachMeters));
			 EXPECT_FLOAT_EQ(base.minX - vis.minX, vis.maxX - base.maxX);
			 return base.minX - vis.minX;
		};
		EXPECT_FLOAT_EQ(padOf(0.0F), 2.0F);
		EXPECT_FLOAT_EQ(padOf(1.5F), 2.0F);
		EXPECT_FLOAT_EQ(padOf(6.5F), 6.5F);
	}


	// The gather keeps each chunk's statics sorted between frames, culls the stretch the view's rows
	// reach, and merges them; its stream must be the one a stable sort of every chunk's query, in
	// the view's order, then the dynamic entities, gives, ties between chunks and with actors
	// included, and must follow an edit, a chunk unloading and reloading, and the camera moving.
	TEST(WorldDepthSort, GatherMatchesOneStableSortAcrossChunksAndEdits) {
		PlacementExecutor executor(AssetRegistry::Get());
		std::unordered_set<world::ChunkCoordinate> placedChunks;
		// The chunks west of the sheet's zero are across its seam, in the sheet's last column.
		const world::ChunkCoordinate west = world::WorldGrid::active().neighbor({world::Sheet::Main, 0, 0}, -1, 0).value();
		const world::ChunkCoordinate northwest = world::WorldGrid::active().neighbor({world::Sheet::Main, 0, 0}, -1, -1).value();
		// Every static and actor gets a template id of its own, which the stream's uprights carry, so an item names
		// what it was gathered from. Actors' ids start at kFirstActorId.
		constexpr uint32_t kFirstActorId = 1000;
		uint32_t		   nextStaticId = 1;
		const auto addChunk = [&](world::ChunkCoordinate coord, const std::vector<std::pair<glm::vec2, float>>& statics) {
			SpatialIndex index;
			for (const auto& [position, anchorY] : statics) {
				PlacedEntity entity;
				entity.defName = "Tree";
				const world::WorldPoint point = world::test::origin() + position;
				EXPECT_EQ(point.chunk(), coord) << "a static stands in the chunk whose index holds it";
				entity.offset = ChunkOffset::of(point);
				entity.anchorRise = anchorY - position.y;
				entity.isTallOccluder = true;
				entity.templateId = nextStaticId++;
				index.insert(entity);
			}
			PlacedEntity shortFlora;
			shortFlora.defName = "Bush";
			shortFlora.offset = ChunkOffset::of(world::test::origin() + statics.front().first);
			shortFlora.templateId = nextStaticId++;
			index.insert(shortFlora);
			AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
			result.coord = coord;
			result.spatialIndex = std::move(index);
			executor.storeChunkResult(std::move(result));
			placedChunks.insert(coord);
		};
		// Both sides of the origin, so the view spans four chunks; anchorY 3 and 5 tie across chunks. The
		// static at (5, 8) has its anchorY far below the view's rows, which the cull must still reach.
		addChunk({world::Sheet::Main, 0, 0}, {{{4.0F, 3.0F}, 3.0F}, {{9.0F, 1.0F}, 5.0F}, {{1.0F, 8.0F}, 8.0F}, {{2.0F, 2.0F}, 1.0F}, {{5.0F, 8.0F}, 45.0F}});
		addChunk(west, {{{-4.0F, 3.0F}, 3.0F}, {{-2.0F, 6.0F}, 6.0F}, {{-400.0F, 3.0F}, 2.0F}});
		addChunk({world::Sheet::Main, 0, -1}, {{{3.0F, -5.0F}, -4.0F}, {{6.0F, -1.0F}, 5.0F}});
		addChunk(northwest, {{{-3.0F, -3.0F}, 3.0F}});

		std::vector<EntitySprite> actors(2);
		actors[0].position = {0.5F, 2.5F};
		actors[0].anchorY = 3.0F;
		actors[0].templateId = kFirstActorId;
		actors[1].position = {-1.0F, -1.0F};
		actors[1].anchorY = -1.0F;
		actors[1].templateId = kFirstActorId + 1;
		const auto actorOf = [&](uint32_t templateId) -> const EntitySprite* {
			for (const EntitySprite& actor : actors) {
				if (actor.templateId == templateId) {
					return &actor;
				}
			}
			return nullptr;
		};
		// A static's position from the landing and depth key, as the stream's items carry them.
		const auto landingPositionOf = [](world::ChunkCoordinate chunk, const PlacedEntity& entity) {
			return world::offset(world::test::origin(), entity.point(world::WorldGrid::active(), chunk));
		};
		const auto landingAnchorOf = [&](world::ChunkCoordinate chunk, const PlacedEntity& entity) {
			return landingPositionOf(chunk, entity).y + entity.anchorRise;
		};

		world::WorldCamera camera;
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));
		const DrawBound			everywhere = DrawBound::everywhere();

		const auto expected = [&]() {
			const VisibleBounds vis = visibleFromLanding(camera, entityCullMarginMeters(AssetRegistry::Get().maxReachMeters()));
			std::vector<world::ChunkCoordinate> order(placedChunks.begin(), placedChunks.end());
			std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.row() != b.row() ? a.row() < b.row() : a.column() < b.column(); });
			const world::WorldPoint low = world::test::origin() + glm::vec2{vis.minX, vis.minY};
			const glm::vec2			size{vis.maxX - vis.minX, vis.maxY - vis.minY};
			std::vector<std::pair<float, uint32_t>> entities;
			for (const auto& coord : order) {
				for (const PlacedEntity* entity : executor.getChunkIndex(coord)->queryBox(world::WorldGrid::active().metersFromCorner(coord, low), size)) {
					if (entity->isTallOccluder) {
						entities.emplace_back(landingAnchorOf(coord, *entity), entity->templateId);
					}
				}
			}
			for (const EntitySprite& actor : actors) {
				if (actor.position.x >= vis.minX && actor.position.x <= vis.maxX && actor.position.y >= vis.minY && actor.position.y <= vis.maxY) {
					entities.emplace_back(actor.anchorY, actor.templateId);
				}
			}
			std::stable_sort(entities.begin(), entities.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
			std::vector<uint32_t> sorted;
			for (const auto& entry : entities) {
				sorted.push_back(entry.second);
			}
			return sorted;
		};
		// Each item's upright carries its entity's draw fields, and the item is where its entity is: moved back from the
		// render frame to the landing the entities are measured from. A static is measured from the corner of the chunk whose
		// index holds it, and its item carries that corner's place in the render frame.
		std::unordered_set<world::ChunkCoordinate> staticChunks;
		const auto entitiesOf = [&](const std::vector<DepthSortItem>& items) {
			const RenderFrame				 frame(camera, 800, 600, 16.0F);
			const glm::vec2					 landing = landingIn(frame);
			std::vector<uint32_t>			 entities;
			for (const DepthSortItem& item : items) {
				const Upright& upright = *item.upright;
				entities.push_back(upright.templateId);
				if (upright.templateId >= kFirstActorId) {
					const EntitySprite* actor = actorOf(upright.templateId);
					EXPECT_NE(actor, nullptr);
					if (actor == nullptr) {
						continue;
					}
					EXPECT_FLOAT_EQ(item.anchorY - landing.y, actor->anchorY);
					EXPECT_FLOAT_EQ(item.position.x - landing.x, actor->position.x);
					EXPECT_FLOAT_EQ(item.position.y - landing.y, actor->position.y);
					continue;
				}
				const PlacedEntity*					  entity = nullptr;
				std::optional<world::ChunkCoordinate> holder;
				for (const world::ChunkCoordinate chunk : placedChunks) {
					for (const PlacedEntity* held : executor.getChunkIndex(chunk)->all()) {
						if (held->templateId == upright.templateId) {
							entity = held;
							holder = chunk;
						}
					}
				}
				EXPECT_TRUE(holder.has_value());
				if (!holder) {
					continue;
				}
				const world::ChunkCoordinate coord = *holder;
				EXPECT_FLOAT_EQ(item.anchorY - landing.y, landingAnchorOf(coord, *entity));
				EXPECT_FLOAT_EQ(item.position.x - landing.x, landingPositionOf(coord, *entity).x);
				EXPECT_FLOAT_EQ(item.position.y - landing.y, landingPositionOf(coord, *entity).y);
				EXPECT_EQ(item.position, frame.meters(coord, upright.position));
				const glm::vec2 inChunk(entity->offset.meters());
				EXPECT_EQ(upright.position, inChunk);
				EXPECT_EQ(upright.anchorY, inChunk.y + entity->anchorRise);
				staticChunks.insert(coord);
			}
			return entities;
		};
		const auto uprightsOf = [&](const std::vector<DepthSortItem>& items) {
			std::unordered_map<uint32_t, const Upright*> uprights;
			for (const DepthSortItem& item : items) {
				if (item.upright->templateId < kFirstActorId) {
					uprights.emplace(item.upright->templateId, item.upright);
				}
			}
			return uprights;
		};

		WorldDepthGather gather;
		std::vector<DepthSortItem> out;
		// Each gather is a frame, drawn in the render frame of the camera as it is then.
		const auto gatherFrame = [&]() {
			const RenderFrame	frame(camera, 800, 600, 16.0F);
			const DrawBound		bound = everywhere.shifted(landingIn(frame).x, landingIn(frame).y);
			// The chunks in view, row by row as the chunk manager lists them
			std::vector<world::ChunkCoordinate> viewChunks(placedChunks.begin(), placedChunks.end());
			std::sort(viewChunks.begin(), viewChunks.end(), [](const auto& a, const auto& b) { return a.row() != b.row() ? a.row() < b.row() : a.column() < b.column(); });
			const RenderContext ctx{executor, viewChunks, &actors, frame, bound, landingIn(frame)};
			gather.gather(ctx, {}, out);
		};
		gatherFrame();
		EXPECT_EQ(out.size(), 12U); // the far static at x -400 is culled
		EXPECT_EQ(entitiesOf(out), expected());
		for (const world::ChunkCoordinate coord : {world::ChunkCoordinate{world::Sheet::Main, 0, -1}, west, northwest}) {
			EXPECT_TRUE(staticChunks.contains(coord)) << "no static checked in chunk " << coord.column() << "," << coord.row();
		}

		// A camera move into another chunk moves the frame, not the statics: each is the same upright as before.
		const auto beforeMove = uprightsOf(out);
		camera.setCenter(world::test::origin() + glm::vec2(-10.0F, -10.0F));
		gatherFrame();
		ASSERT_NE(RenderFrame(camera, 800, 600, 16.0F).anchor(), (world::ChunkCoordinate{world::Sheet::Main, 0, 0}));
		EXPECT_EQ(entitiesOf(out), expected());
		for (const auto& [entity, upright] : uprightsOf(out)) {
			const auto before = beforeMove.find(entity);
			if (before != beforeMove.end()) {
				EXPECT_EQ(upright, before->second);
			}
		}
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));

		ASSERT_TRUE(executor.removeEntity({world::Sheet::Main, 0, 0}, world::test::origin() + glm::vec2{9.0F, 1.0F}, "Tree"));
		gatherFrame();
		EXPECT_EQ(out.size(), 11U);
		EXPECT_EQ(entitiesOf(out), expected());

		// A chunk that unloads leaves the stream, and comes back with the index it reloads with.
		placedChunks.erase(west);
		gatherFrame();
		EXPECT_EQ(out.size(), 9U);
		EXPECT_EQ(entitiesOf(out), expected());
		addChunk(west, {{{-4.0F, 3.0F}, 7.0F}});
		gatherFrame();
		EXPECT_EQ(out.size(), 10U);
		EXPECT_EQ(entitiesOf(out), expected());

		// Moving the camera culls the same statics differently, then changes which chunks reach the view.
		camera.setCenter(world::test::origin() + glm::vec2(10.0F, 0.0F));
		gatherFrame();
		EXPECT_EQ(entitiesOf(out), expected());
		camera.setCenter(world::test::origin() + glm::vec2(-390.0F, 0.0F));
		placedChunks.erase(west);
		addChunk(west, {{{-4.0F, 3.0F}, 7.0F}, {{-400.0F, 3.0F}, 2.0F}});
		gatherFrame();
		EXPECT_EQ(out.size(), 1U);
		EXPECT_EQ(entitiesOf(out), expected());
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));
		gatherFrame();
		EXPECT_EQ(entitiesOf(out), expected());
	}

	// At every turn of the view the statics come in the order of their trunks down the screen, equal ones as the index has
	// them, however they were sorted for the turn before; and back at no turn the stream is what it was.
	TEST(WorldDepthSort, GatherOrdersByTheScreenAtAnyTurn) {
		PlacementExecutor executor(AssetRegistry::Get());
		SpatialIndex	  index;
		const world::ChunkCoordinate coord{world::Sheet::Main, 0, 0};
		uint32_t					 nextId = 1;
		// A block of trees in rows, two on one spot, each foot half a metre down the screen from its place.
		for (int row = 0; row < 6; ++row) {
			for (int column = 0; column < 6; ++column) {
				PlacedEntity tree;
				tree.defName = "Tree";
				tree.offset = ChunkOffset::of(world::test::origin() + glm::dvec2(100.0 + column * 2.0, 100.0 + (column == 5 ? 3 : row) * 2.0));
				tree.anchorRise = 0.5F;
				tree.isTallOccluder = true;
				tree.templateId = nextId++;
				index.insert(tree);
			}
		}
		AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
		result.coord = coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));

		world::WorldCamera camera;
		camera.setCenter(world::test::origin() + glm::dvec2(105.0, 105.0));
		const std::vector<EntitySprite>	   actors;
		const std::vector<world::ChunkCoordinate> viewChunks{coord};
		WorldDepthGather				   gather;
		std::vector<DepthSortItem>		   out;
		std::vector<uint32_t>			   unturned;
		for (const double degrees : {0.0, 1.0, 5.0, 17.0, 45.0, 90.0, 180.0, 0.0}) {
			SCOPED_TRACE(degrees);
			camera.setTurn(degrees * std::numbers::pi / 180.0);
			const RenderFrame frame(camera, 800, 600, 16.0F);
			const DrawBound	  everywhere = DrawBound::everywhere();
			gather.gather(RenderContext{executor, viewChunks, &actors, frame, everywhere, landingIn(frame)}, {}, out);
			ASSERT_EQ(out.size(), 36U);
			std::vector<uint32_t> order;
			for (const DepthSortItem& item : out) {
				order.push_back(item.upright->templateId);
			}
			for (size_t place = 1; place < out.size(); ++place) {
				const float before = frame.toScreen(out[place - 1].position).y;
				const float after = frame.toScreen(out[place].position).y;
				EXPECT_LE(before, after + 0.05F) << "a tree higher on the screen drawn over a lower one";
				if (out[place - 1].position == out[place].position) {
					EXPECT_LT(order[place - 1], order[place]) << "two on one spot keep their order";
				}
			}
			if (degrees == 0.0 && unturned.empty()) {
				unturned = order;
			} else if (degrees == 0.0) {
				EXPECT_EQ(order, unturned);
			}
			if (degrees == 180.0) {
				EXPECT_NE(order, unturned) << "seen from behind";
			}
		}
	}

	// A wall graph's stretch of strips, sorted already, is merged with the statics and the actors by
	// anchor; on one anchor a static draws first, then the wall's strip, then an actor
	// (walls-with-height 8.3).
	TEST(WorldDepthSort, GatherMergesWallStretches) {
		PlacementExecutor executor(AssetRegistry::Get());
		SpatialIndex	  index;
		for (const float anchorY : {1.0F, 2.0F, 5.0F}) {
			PlacedEntity entity;
			entity.defName = "Tree";
			entity.offset = ChunkOffset::of(world::test::origin() + glm::vec2{1.0F, anchorY});
			entity.isTallOccluder = true;
			index.insert(entity);
		}
		AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
		result.coord = {world::Sheet::Main, 0, 0};
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
		const std::vector<world::ChunkCoordinate> viewChunks{{world::Sheet::Main, 0, 0}};

		std::vector<EntitySprite> actors(2);
		actors[0].position = {3.0F, 2.0F};
		actors[0].anchorY = 2.0F;
		actors[1].position = {3.0F, 4.0F};
		actors[1].anchorY = 4.0F;

		std::vector<Upright> wall(3);
		for (uint32_t strip = 0; strip < 3; ++strip) {
			wall[strip].anchorY = 2.0F + static_cast<float>(strip);
			wall[strip].position = {2.0F, 0.0F};
			wall[strip].strip = strip;
			wall[strip].wallGraph = 7;
		}
		const std::vector<WallStretch> stretches{{std::span<const Upright>(wall), {0.0F, 0.0F}}, {}};

		world::WorldCamera camera;
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));
		const DrawBound		everywhere = DrawBound::everywhere();
		const RenderFrame ctxFrame(camera, 8000, 6000, 16.0F);
		const DrawBound ctxBound = everywhere.shifted(landingIn(ctxFrame).x, landingIn(ctxFrame).y);
		const RenderContext ctx{executor, viewChunks, &actors, ctxFrame, ctxBound, landingIn(ctxFrame)};
		WorldDepthGather	gather;
		std::vector<DepthSortItem> out;
		gather.gather(ctx, stretches, out);
		EXPECT_EQ(gather.stripUprightCount(), 3U);
		// Per upright: its anchor, and the wall strip it is, or -1 for a tree or an actor.
		std::vector<std::pair<float, int>> order;
		for (const DepthSortItem& item : out) {
			order.emplace_back(item.anchorY, item.upright->wallGraph == 7 ? static_cast<int>(item.upright->strip) : -1);
		}
		const std::vector<std::pair<float, int>> expected{{1.0F, -1}, {2.0F, -1}, {2.0F, 0}, {2.0F, -1}, {3.0F, 1}, {4.0F, 2}, {4.0F, -1}, {5.0F, -1}};
		EXPECT_EQ(order, expected);
		ASSERT_EQ(out.size(), 8U);
		EXPECT_EQ(out[1].upright->position, glm::vec2(1.0F, 2.0F)) << "the tree before the wall's strip";
		EXPECT_EQ(out[3].upright->position, glm::vec2(3.0F, 2.0F)) << "the actor after it";
	}

	// Under the cover only uprights within reach of what the bound holds are gathered, statics and
	// actors alike, in the order the whole view gives them; an empty bound gathers nothing.
	TEST(WorldDepthSort, GatherCullsToTheDrawBound) {
		PlacementExecutor executor(AssetRegistry::Get());
		SpatialIndex	  index;
		for (const auto& [position, anchorY] : std::vector<std::pair<glm::vec2, float>>{{{2.0F, 2.0F}, 2.0F}, {{1.0F, 4.0F}, 4.0F}, {{20.0F, 2.0F}, 1.0F}}) {
			PlacedEntity entity;
			entity.defName = "Tree";
			entity.offset = ChunkOffset::of(world::test::origin() + position);
			entity.anchorRise = anchorY - position.y;
			entity.isTallOccluder = true;
			index.insert(entity);
		}
		AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
		result.coord = {world::Sheet::Main, 0, 0};
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
		const std::vector<world::ChunkCoordinate> viewChunks{{world::Sheet::Main, 0, 0}};

		std::vector<EntitySprite> actors(2);
		actors[0].position = {3.0F, 3.0F};
		actors[0].anchorY = 3.0F;
		actors[1].position = {-20.0F, 3.0F};
		actors[1].anchorY = 3.0F;

		world::WorldCamera camera;
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));
		const float reach = entityCullMarginMeters(AssetRegistry::Get().maxReachMeters());
		DrawBound	seen;
		seen.add({0.0F, 5.0F, 0.0F, 5.0F});
		const RenderFrame ctxFrame(camera, 8000, 6000, 16.0F);
		const DrawBound ctxBound = seen.shifted(landingIn(ctxFrame).x, landingIn(ctxFrame).y);
		const RenderContext ctx{executor, viewChunks, &actors, ctxFrame, ctxBound, landingIn(ctxFrame)};
		WorldDepthGather	gather;
		std::vector<DepthSortItem> out;
		gather.gather(ctx, {}, out);
		std::vector<glm::vec2> positions;
		for (const DepthSortItem& item : out) {
			positions.push_back(item.upright->position);
		}
		// The tree at x 20 and the actor at x -20 lie past the box's reach.
		ASSERT_LT(reach, 10.0F);
		EXPECT_EQ(positions, (std::vector<glm::vec2>{{2.0F, 2.0F}, {3.0F, 3.0F}, {1.0F, 4.0F}}));

		// Just inside the reach still gathers.
		DrawBound near;
		near.add({20.0F - reach + 0.01F, 30.0F, 0.0F, 5.0F});
		const RenderFrame nearCtxFrame(camera, 8000, 6000, 16.0F);
		const DrawBound nearCtxBound = near.shifted(landingIn(nearCtxFrame).x, landingIn(nearCtxFrame).y);
		const RenderContext nearCtx{executor, viewChunks, &actors, nearCtxFrame, nearCtxBound, landingIn(nearCtxFrame)};
		gather.gather(nearCtx, {}, out);
		ASSERT_EQ(out.size(), 1U);
		EXPECT_EQ(out.front().upright->position, glm::vec2(20.0F, 2.0F));

		// The view alone holds all five, so the culls above are the bound's.
		const DrawBound		everywhere = DrawBound::everywhere();
		const RenderFrame wholeCtxFrame(camera, 8000, 6000, 16.0F);
		const DrawBound wholeCtxBound = everywhere.shifted(landingIn(wholeCtxFrame).x, landingIn(wholeCtxFrame).y);
		const RenderContext wholeCtx{executor, viewChunks, &actors, wholeCtxFrame, wholeCtxBound, landingIn(wholeCtxFrame)};
		gather.gather(wholeCtx, {}, out);
		EXPECT_EQ(out.size(), 5U);

		const DrawBound		nothing;
		const RenderFrame emptyCtxFrame(camera, 8000, 6000, 16.0F);
		const DrawBound emptyCtxBound = nothing.shifted(landingIn(emptyCtxFrame).x, landingIn(emptyCtxFrame).y);
		const RenderContext emptyCtx{executor, viewChunks, &actors, emptyCtxFrame, emptyCtxBound, landingIn(emptyCtxFrame)};
		gather.gather(emptyCtx, {}, out);
		EXPECT_TRUE(out.empty());
	}

	// ─── Parts items (rotatable-placed-items 8 and 6.9) ──────────────────────────────────────────────────

	namespace {

		// A 3 m bench with a 2.2 m chimney against its east end: its reach is the chimney's top, 2.59 m, past the
		// 2 m least margin and past the turn-0 template's own reach.
		class PartsGatherTest : public parts_fixtures::PartsTest {
		  protected:
			void SetUp() override {
				PartsTest::SetUp();
				using parts_fixtures::block;
				using parts_fixtures::place;
				writeDef(
					"Forge", "<parts>" + block("bench", -1.5F, -0.5F, 1.5F, 0.5F, 0.0F, 0.8F) + block("chimney", 1.5F, -0.15F, 1.8F, 0.15F, 0.0F, 2.2F) +
								 "</parts><placements>" + place("bench") + place("chimney") + "</placements>"
				);
				ASSERT_NE(load("Forge"), nullptr);
				forge = AssetRegistry::Get().templateId("Forge", {});
				ASSERT_NE(forge, 0U);
			}

			// One record a strip, as DynamicEntityRenderSystem makes them.
			void addItem(glm::vec2 position, double degrees) {
				const ItemLayout* layout = AssetRegistry::Get().stripLayout(forge, turnQuantaFromDegrees(degrees));
				ASSERT_NE(layout, nullptr);
				for (uint32_t strip = 0; strip < layout->layout.strips.size(); ++strip) {
					EntitySprite record;
					record.templateId = forge;
					record.position = position;
					record.anchorY = computeAnchorY(position.y, layout->layout.strips[strip].anchorLocalY, 1.0F);
					record.itemLayout = layout;
					record.strip = strip;
					actors.push_back(record);
				}
			}

			uint32_t gathered() {
				PlacementExecutor								executor(AssetRegistry::Get());
				const std::vector<world::ChunkCoordinate> viewChunks;
				const RenderFrame ctxFrame(camera, 800, 600, 16.0F);
				const DrawBound ctxBound = DrawBound::everywhere().shifted(landingIn(ctxFrame).x, landingIn(ctxFrame).y);
				const RenderContext ctx{executor, viewChunks, &actors, ctxFrame, ctxBound, landingIn(ctxFrame)};
				std::vector<DepthSortItem> out;
				gather.gather(ctx, {}, out);
				EXPECT_EQ(gather.stripUprightCount(), out.size()) << "every upright here is a strip";
				return gather.stripUprightCount();
			}

			uint32_t				  forge = 0;
			std::vector<EntitySprite> actors;
			world::WorldCamera		  camera;
			WorldDepthGather		  gather;
		};

	} // namespace

	// At 270 degrees the chimney stands at the north end and its top reaches 2.59 m north of the pivot: an item 2.5 m
	// below the view's bottom edge still draws into the view, and is gathered.
	TEST_F(PartsGatherTest, ATurnedItemJustOutsideTheViewIsGathered) {
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));
		const VisibleBounds view = visibleFromLanding(camera, 0.0F);
		const float			reach = AssetRegistry::Get().maxReachMeters();
		ASSERT_GT(reach, 2.5F);
		addItem({0.0F, view.maxY + 2.5F}, 270.0);
		float north = 0.0F;
		for (const ItemStrip& strip : actors.front().itemLayout->layout.strips) {
			north = std::min(north, strip.minY);
		}
		ASSERT_LT(view.maxY + 2.5F + north, view.maxY) << "its chimney's top is on screen";
		EXPECT_EQ(gathered(), actors.size());
		actors.clear();
		addItem({0.0F, view.maxY + reach + 0.1F}, 270.0);
		EXPECT_EQ(gathered(), 0U) << "past the reach nothing of it can show";
	}

	// The planner is sized from the strips in the stream: kept layouts the view doesn't hold add nothing.
	TEST_F(PartsGatherTest, TheStripCountIsTheStreamsWhateverTheRegistryKeeps) {
		camera.setCenter(world::test::origin() + glm::vec2(0.0F, 0.0F));
		addItem({0.0F, 0.0F}, 45.0);
		const uint32_t withOneLayout = gathered();
		EXPECT_EQ(withOneLayout, actors.size());
		for (uint32_t turn = 0; turn < 10000; ++turn) {
			ASSERT_NE(AssetRegistry::Get().stripLayout(forge, turn), nullptr);
		}
		EXPECT_EQ(gathered(), withOneLayout) << "10,000 kept layouts";
		actors.clear();
		EXPECT_EQ(gathered(), 0U) << "no item in view: the bound is the template slots', as before parts items";
	}

} // namespace assets
