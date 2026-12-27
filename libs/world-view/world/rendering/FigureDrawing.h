#pragma once

// The skeleton figures of one frame (docs/technical/rendering/skeleton-figures.md, sections 5.1, 5.9, and 5.14): what
// each is doing is read from the sim into a figure key, and each holds one mesh, its own, for as long as its key
// stays. A new key's mesh is built on FigureBuilder's threads while the figure draws the one it holds, so a walker is
// drawn a frame behind his pose, at the place he is. What he touches he is never behind: a mesh for a figure with
// none, or that lies down, sits down, gets up, takes something up, or sets his hands to something, is built in the
// frame. Only figures by the camera hold meshes: one coming near the ground it shows has one built ahead, and one gone
// from there lets go of his. What reads a figure as drawn (a click, the selection outline, a marker over its head)
// asks here, sections 5.11 and 5.12.
//
// A figure seated in an item is a record a slice of its mesh, each keyed among the item's depth strips (section 5.9).
//
// What a figure carries in both arms (section 4.11) is not in his mesh. It is drawn from its own asset as records of
// its own, the strips of the crated item or the sprites of the pile it is on the ground, between the two runs his mesh is cut into about
// it, all at his depth key. His key holds the box the thing fills and nothing else of it.
//
// A cover's cloth (section 5.16) is its script's answer for one figure lying down once, kept here: a mesh at another
// detail level, and his shape for a click, are cut from the kept cloth and never run the script. A frame runs one
// cover script at most, for whoever has waited longest; a sleeper whose cloth is not spread yet is drawn lying
// without it. Each cover's script is readied once and kept until the asset registry reloads.

#include "world/rendering/FigureBuilder.h"
#include "world/rendering/FigureKey.h"
#include "world/rendering/PackagedLayout.h"
#include "world/rendering/ViewFrame.h"

#include <assets/AssetDefinition.h>
#include <assets/figure/FigureBody.h>
#include <assets/figure/FigureDef.h>
#include <assets/MeshSilhouette.h>
#include <assets/figure/FigureLook.h>
#include <assets/figure/FigureMesh.h>
#include <assets/figure/FigurePose.h>
#include <assets/placement/EntitySprite.h>
#include <assets/placement/WorldDepthSort.h>
#include <cedar/graphics/Rect.h>
#include <ecs/CreaturePose.h>
#include <ecs/EntityID.h>
#include <ecs/components/Body.h>
#include <ecs/figure/WornLooks.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecs {
	class World;
}

namespace worldview {

	class FigureDrawing {
	  public:
		/// What the last frame's figures cost, for /api/state?what=uprights.
		struct Counters {
			uint32_t meshesBuilt = 0;		///< meshes that came in this frame, wherever they were built
			uint32_t meshesWaited = 0;		///< of them, those built in the frame, for figures that could not do without
			uint32_t meshesBehind = 0;		///< figures in view drawn at another key than their pose's
			uint32_t buildMicroseconds = 0; ///< spent building them, over every thread
			uint32_t waitMicroseconds = 0;	///< the frame waited for those built in it
			uint32_t orderLoops = 0;		///< part-order loops in the meshes this frame's figures drew
			uint32_t heldMeshes = 0;		///< meshes held
			size_t	 heldBytes = 0;
			uint32_t people = 0;			///< distinct people (a body in an outfit) the frame's figures are
			uint32_t coverScriptRuns = 0;		  ///< cover scripts run this frame
			uint32_t coverScriptMicroseconds = 0; ///< spent in them, on the main thread
			uint32_t coverRunsDeferred = 0;		  ///< sleepers drawn without their cover, its script's run put off
			uint32_t cachedCloths = 0;			  ///< cloths held
			uint64_t meshBuildsTotal = 0;		  ///< meshes built since the game began
			uint64_t posesTotal = 0;			  ///< changes of key of the figures in view since then
			uint64_t posesDrawnTotal = 0;		  ///< changes of the mesh they draw: the poses of them that were seen
			uint64_t coverScriptRunsTotal = 0;	  ///< cover scripts run since the game began
		};

		/// One frame's inputs: the seconds it advances clips and turns by (the frame's, at the player's speed), what
		/// positions and turns are measured in, the camera's density, and the ground the camera shows in the view's
		/// metres, which is everywhere until a caller says.
		struct Frame {
			float			  seconds = 0.0F;
			ViewFrame		  view;
			float			  pixelsPerMeter = 0.0F;
			glm::vec2		  visibleLow{std::numeric_limits<float>::lowest()};
			glm::vec2		  visibleHigh{std::numeric_limits<float>::max()};
		};

		/// Starts a frame: the counters reset, the meshes built since the last come in, everything is dropped when the
		/// asset registry was cleared, and every mesh and shape when another view config started running
		/// (GameViewConfig::revision), those being built included.
		void beginFrame(const Frame& frame);

		/// Takes `entity` into the frame: a creature whose def is the figure def `def`, doing what `pose` says. Its clip is
		/// advanced and its turn eased in its AnimationState, and its key's mesh asked for when it is not the one it holds.
		/// In view is with its origin no further from the visible ground than its own height and a half. A mesh that
		/// cannot be built is logged once a person and not tried again until the registry is cleared.
		void add(ecs::World& world, ecs::EntityID entity, const assets::AssetDefinition& def, const ecs::CreaturePose& pose);

		/// Once every figure of the frame is in: builds, all together, the meshes that figures in view cannot be drawn
		/// without.
		void buildNeeded();

		/// Appends the frame's figures to `records`, after buildNeeded and once every item is in: one a figure, or one a
		/// slice for a figure seated in an item, or for a figure carrying something his mesh's two runs with the thing's
		/// sprites between. None for a figure with no mesh. A standing figure is keyed after the low solids it stands
		/// beside (assets::figureKeyBeside), their spans in the records' metres; a figure lying down or resting on an
		/// item keeps the key it has. Figures left at one key (two beside one bed, one beside it and one asleep on it)
		/// are then keyed a float apart: whoever rests on the item first, then by their origins from north to south. A
		/// seated figure's records take their slices' keys, each a key no other slice of any figure has, and nobody
		/// standing by shares one. What a figure has and does not hold in his arms is a thing standing on the ground by
		/// him, after them all.
		void finish(std::vector<assets::EntitySprite>& records, std::span<const assets::GroundSpan> spans);

		/// Ends a frame: figures not in it are forgotten.
		void endFrame();

		/// Until every mesh asked for is built, so a test's next frame draws every figure at its own pose.
		void waitForBuilds() { builder.waitUntilIdle(); }

		[[nodiscard]] const Counters& counters() const { return frameCounters; }

		/// Where a lying figure's head ends, for what stands clear of it.
		struct HeadEnd {
			/// On the line from the hips through the drawn head's centre, as far that way as anything the figure draws
			/// reaches, hair and hat included, in view metres from its origin.
			glm::vec2 point{0.0F};
			glm::vec2 away{0.0F}; ///< the way the head points, a unit vector on the screen
		};

		/// A figure where the last frame drew it.
		struct Placed {
			world::WorldPoint origin;	  ///< its mesh's origin on the ground
			glm::vec2		  position{0.0F}; ///< the same in the frame's view, as its record has it
			float			  rotation = 0.0F; ///< what its record draws the mesh and its shape turned by, in radians
			float			  anchorY = 0.0F; ///< its record's depth key; seated in an item, its front-most slice's
			glm::vec2		  crown{0.0F};	  ///< the top of its head and hair, in view metres from its origin
			bool			  paintsPastOutline = false; ///< its mesh would hide an outline drawn behind it (FigureMesh)
			std::optional<HeadEnd> lyingHead;			 ///< none for a figure that is not lying
		};
		/// None for an entity the last frame drew no figure for.
		[[nodiscard]] std::optional<Placed> placed(ecs::EntityID entity) const;

		/// The shape of `entity` as the last frame drew it (FigureMesh::outlineHulls), in view metres from its origin before
		/// Placed::rotation:
		/// whether a point of the world is on it (inside one of the convex polygons, and for a figure seated in an
		/// item not where a strip of the item is drawn over him; or on a sprite of what he carries), and their union
		/// in millimetres, which the selection outline is: the outline is his own and leaves out what he carries. False and null for an entity the last frame drew no figure for. A shape costs a build of its own, so it is built
		/// when first asked for at a key and kept while it is asked for.
		[[nodiscard]] bool							 covers(ecs::EntityID entity, world::WorldPoint point);
		[[nodiscard]] const assets::AssetSilhouette* outlineOf(ecs::EntityID entity);

		/// The outline of a figure seated in an item, a piece a slice: the open lines of outlineOf that lie on the
		/// slice's own parts, in view metres from its origin before Placed::rotation, and the slice's depth key, ascending. Empty for a figure
		/// drawn as one record, whose outline is outlineOf's rings.
		struct OutlinePiece {
			float								anchorY = 0.0F;
			std::vector<std::vector<glm::vec2>> lines;
		};
		[[nodiscard]] std::vector<OutlinePiece> slicedOutlineOf(ecs::EntityID entity);

		/// The cover scripts a frame runs. A run of the shipped blanket's is a few milliseconds, so a dormitory lying
		/// down together is covered a sleeper a frame.
		static constexpr uint32_t kCoverRunsPerFrame = 1;

	  private:
		/// One person of a figure def: no body is the def's base body, which a figure with no ecs::Body is drawn as,
		/// and no worn is the def's first outfit, which a figure with no ecs::Inventory wears.
		struct Person {
			const assets::FigureDef* figure = nullptr;
			std::optional<ecs::Body> body;
			std::optional<ecs::WornLooks> worn;
			bool					 operator==(const Person&) const = default;
		};
		struct PersonHash {
			[[nodiscard]] size_t operator()(const Person& person) const;
		};
		/// A person's body and outfit, resolved once.
		struct Look {
			std::shared_ptr<const assets::FigureLook> drawn;
			const Person*	   who = nullptr; ///< its key in the looks
			uint32_t		   person = 0;	  ///< FigureKey::person
			mutable uint64_t   usedFrame = 0; ///< the last frame a figure was recorded with it
			float			   legLength = 0.0F;
			float			   lyingLength = 0.0F; ///< head's centre to the hips, lying
			float			   reach = 0.0F;	   ///< how far from the visible ground its origin may be and it still be in view
		};
		/// A mesh and what it was built from.
		struct Built {
			FigureKey								  key;
			std::shared_ptr<const assets::FigureMesh> mesh;
			std::shared_ptr<const assets::FigureLook> look;
		};
		/// One sprite of a pile he carries: where it lies from the pile's middle before his turn, how far south of
		/// where it lies its ground key is, and its template's box.
		struct CarriedPiece {
			uint32_t	templateId = 0;
			glm::vec2	offset{0.0F};
			float		scale = 1.0F;
			glm::vec4	colorTint{1.0F};
			float		keyOffset = 0.0F;
			cedar::Rect bounds;
		};
		/// What one kind of carried thing is drawn from (skeleton-figures 4.11), kept across frames until the registry
		/// reloads: its box, and a pile's sprites or, for packaged furniture, the item on its crate, whose strips at
		/// his turn are its records (PackagedLayout.h).
		struct CarriedLook {
			assets::FigureCarried	  box;
			std::optional<CratedItem> crate;
			std::vector<CarriedPiece> pieces;
		};
		/// A turn a carried crate was drawn at, and the frame it last was.
		struct CrateTurn {
			uint32_t crateTemplate = 0;
			uint32_t itemTemplate = 0;
			uint32_t turnQuanta = 0;
			uint64_t frame = 0;
		};
		struct Held {
			Built	 drawn;	  ///< what it draws, whose key is not its pose's while its own is built; no mesh for none
			Built	 arrived; ///< what came in since its last frame
			FigureKey pose;	  ///< its pose's key
			uint64_t frame = 0;
			const Look*								  look = nullptr;
			std::vector<ecs::EntityID>				  worn; ///< the garments `look` was made from
			glm::vec2								  ground{0.0F};		///< where its pose or its Location puts it
			bool									  atPosePoint = false;
			std::optional<float>					  restingKey;
			glm::vec2								  position{0.0F};
			float									  itemRest = 0.0F; ///< StandingView::itemRest of the item he is on or in; 0 on none
			float									  rotation = 0.0F; ///< what the mesh he draws is drawn turned by
			float									  anchorY = 0.0F;
			bool									  standing = false; ///< keyed at its origin: not lying, resting on nothing
			/// The y of the item it sat in last, in the frame's metres, and the depth key of each slice of its mesh as
			/// the last frame drew it (finish).
			float			   seatY = 0.0F;
			std::vector<float> sliceKeys;
			bool									  inView = false;
			bool needed = false; ///< it cannot be drawn until its pose's mesh is built
			/// The turn his pose asks for this frame, in radians.
			float turn = 0.0F;
			/// What he has in both arms, null with nothing, and what of his inventory it was looked up from, so the
			/// registry is asked again only when that changes.
			std::shared_ptr<const CarriedLook> carried;
			bool							   carriedRead = false;
			uint64_t						   carriedPackage = 0; ///< the packaged entity's id and one, 0 for an armful
			ecs::EntityID					   carriedItem = ecs::kInvalidEntity; ///< the armful's one unique thing
			std::string						   carriedDef;
			uint32_t						   carriedQuantity = 0;
			/// Whether his mesh is cut for it, so it is drawn between the mesh's two runs; else it is on the ground by
			/// him. The turn it has: his while he holds it, and the last he held it at once it is down. How many
			/// records it has this frame. One he never held in this view (he came into view lying down) has his heading.
			bool   carriedInArms = false;
			float  carriedTurn = 0.0F;
			bool   carriedTurnKnown = false;
			size_t carriedRecords = 0;
		};
		/// What one cloth is spread from: a cover, the figure under it and how it lies, and the seed.
		struct ClothKey {
			const assets::UseCover*	 cover = nullptr;
			const assets::FigureDef* figure = nullptr;
			uint32_t				 person = 0;
			const assets::ClipDef*	 clip = nullptr;
			int32_t					 restTopMillimeters = 0;
			uint32_t				 seed = 0;
			bool					 operator==(const ClothKey&) const = default;
		};
		struct ClothKeyHash {
			[[nodiscard]] size_t operator()(const ClothKey& key) const;
		};
		struct Spread {
			std::shared_ptr<const assets::CoverCloth> cloth; ///< null when its script failed
			uint64_t								  usedFrame = 0;
		};
		/// A sleeper whose cover's script has not run yet.
		struct CoverWait {
			uint64_t since = 0; ///< the frame he first needed it
			uint64_t asked = 0; ///< the last frame he was drawn needing it
		};
		struct Shape {
			std::vector<std::vector<glm::vec2>>	   hulls;
			std::optional<assets::AssetSilhouette> outline; ///< the hulls' union, once asked for
			/// A figure seated in an item: its slices, the slice each hull is of, and the outline cut among them, once
			/// asked for.
			std::vector<assets::FigureSlice>								slices;
			std::vector<uint32_t>											hullSlices;
			std::optional<std::vector<std::vector<std::vector<glm::vec2>>>> sliceLines;
			uint64_t							   usedFrame = 0;
		};

		/// The look of `entity`, a figure of `def`, in what it has on: the def's base body for one with no Body, its first
		/// outfit for one with no Inventory. `mine` keeps the look and the garments it was read from.
		[[nodiscard]] const Look* lookOf(const ecs::World& world, ecs::EntityID entity, const assets::AssetDefinition& def, Held& mine);
		[[nodiscard]] FigureBuilder::Job jobFor(ecs::EntityID entity, const Held& mine);
		/// Counts a build, and remembers and logs one that failed; whether it has a mesh.
		bool tookBuild(const FigureBuilder::Finished& done);
		/// Has `mine` draw `mesh` from now on.
		void draw(Held& mine, Built mesh);
		[[nodiscard]] Shape*									shapeOf(ecs::EntityID entity);
		/// The kept cloth `key`'s cover spread over its figure. Null for a key with no cover and for a script that
		/// failed (logged once a cover).
		[[nodiscard]] std::shared_ptr<const assets::CoverCloth> clothOf(const FigureKey& key);
		/// Whether the cloth at `key` is spread: kept already, or its script run now, which a frame does once and
		/// for the sleeper who has waited longest. False leaves him waiting.
		[[nodiscard]] bool clothReady(const ClothKey& key, const Look& look);
		/// Reads what `entity` has in both arms into `mine` (4.11), from what the sim already holds: a packaged thing
		/// he has lifted is that item on its crate, and an armful, one two-hand good mirrored in both hands, is the pile it would be on
		/// the ground. Anything else he has (in one hand, on the belt, in the pack) is not drawn.
		void readCarried(ecs::World& world, ecs::EntityID entity, Held& mine);
		[[nodiscard]] std::shared_ptr<const CarriedLook> crateLook(const std::string& itemDefName);
		[[nodiscard]] std::shared_ptr<const CarriedLook> pileLook(const ecs::World& world, const std::string& defName, ecs::EntityID uniqueItem, uint32_t quantity);
		/// How many records a carried thing has at a turn: a pile's sprites, or the strips of a crate's and its item's
		/// layouts there.
		[[nodiscard]] static size_t carriedPieces(const CarriedLook& carried, float turn);
		/// The ground under the middle of what `mine` has: under his arms, or where it stands set down by him.
		[[nodiscard]] static glm::vec2 carriedGround(const Held& mine);
		/// Writes the records of what `mine` has: at his key in his arms, at its own where it stands.
		void writeCarried(const Held& mine, std::span<assets::EntitySprite> into);
		/// Where the mesh `mine` draws goes and its depth key, from the key that mesh was built at.
		void place(Held& mine) const;
		/// The depth key of a slice of the figure `mine` is: just after its strip of the item, or for a slice before
		/// or after the whole item, where its parts stand when that is further from the item than its edge.
		[[nodiscard]] static float sliceKey(const Held& mine, const assets::FigureSlice& slice);
		/// The key the last frame drew the slice of `mine`'s mesh at that is placed as `slice` is, which is
		/// sliceKey's but for sitters in a row; sliceKey's for a place his mesh has no slice at.
		[[nodiscard]] static float drawnKey(const Held& mine, const assets::FigureSlice& slice);

		Frame														 frame;
		uint64_t													 frameIndex = 0;
		uint64_t													 registryGeneration = 0;
		uint64_t													 viewRevision = 0;
		Counters													 frameCounters;
		uint64_t													 meshBuilds = 0;
		uint64_t													 posesAsked = 0;
		uint64_t													 posesDrawn = 0;
		uint64_t													 coverScriptRuns = 0;
		std::unordered_map<Person, Look, PersonHash>				 looks;
		uint32_t													 peopleNumbered = 0; ///< never reused, so no kept mesh is another person's
		/// What could not be built, at any step of its cycle and any turn, so none of it is tried again.
		std::unordered_set<FigureKey, FigureKeyHash> failed;
		std::unordered_map<ecs::EntityID, Held>						 held;
		/// This frame's figures, in the order they came.
		std::vector<std::pair<ecs::EntityID, Held*>> figures;
		std::unordered_map<FigureKey, Shape, FigureKeyHash>			 shapes;
		/// The carried things looked up since the registry loaded or the view config changed: a crated item by its
		/// template on the crate, a pile by its template and how many sprites it is. Null for one that cannot be drawn.
		std::unordered_map<uint64_t, std::shared_ptr<const CarriedLook>> carriedLooks;
		/// The figure defs already logged as having no carry and hold clips.
		std::unordered_set<std::string> carriedUnheldLogged;
		/// The turns carried crates were drawn at lately. Their layouts are asked for each frame (endFrame), so the
		/// registry and the renderer keep them and their views while a carrier turns back and forth through them.
		std::vector<CrateTurn> crateTurns;
		std::unordered_map<ClothKey, Spread, ClothKeyHash>			 cloths;
		std::unordered_map<ClothKey, CoverWait, ClothKeyHash>		 coverWaits;
		std::unordered_map<const assets::UseCover*, assets::CoverScript> coverScripts; ///< each cover's, readied at its first run
		std::vector<std::pair<const assets::FigureDef*, uint32_t>>	 refused; ///< each def's people whose mesh failed, each logged once
		std::vector<std::pair<const assets::FigureDef*, uint32_t>>	 coarsened; ///< and whose mesh was too big at its level, each logged once; in other clothes he has another number
		std::vector<const assets::UseCover*>						 failedCovers; ///< covers whose script failed, each logged once
		FigureBuilder												 builder;
	};

} // namespace worldview
