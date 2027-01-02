#pragma once

// Asset Registry
// Central catalog for asset definitions loaded from XML files.
// Handles definition loading, generator invocation, and template caching.

#include "assets/AssetChecks.h"
#include "assets/AssetDefinition.h"
#include "assets/AssetValidator.h"
#include "assets/IAssetGenerator.h"
#include "assets/ItemView.h"
#include "assets/MeshSilhouette.h"
#include "assets/MotionDef.h"
#include "assets/NamedFiles.h"
#include "assets/SilhouettePrewarm.h"
#include "assets/TessellatedPaths.h"
#include "assets/TreeTraits.h"

#include <polygon/Polygon.h>
#include <cedar/vector/Types.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace pugi {
	class xml_node;
}

namespace assets {

	/// Snapshot of asynchronous asset loading. All fields are atomic so the splash
	/// (main thread) can poll them while the load worker writes them.
	struct LoadProgress {
		std::atomic<bool> started{false};
		std::atomic<bool> done{false};
		std::atomic<int>  defsLoaded{0};
	};

	/// Central registry for asset definitions and generated templates.
	/// Assets are loaded from XML definition files and can be generated on demand.
	class AssetRegistry {
	  public:
		/// Get the singleton registry instance
		static AssetRegistry& Get();

		/// Load asset definitions from an XML file
		/// @param xmlPath Path to the XML definitions file
		/// @param checks Which checks the load runs
		/// @return true if loading succeeded. A generator script that is missing is only logged: AssetValidator is what
		///         reports one, and only loadDefinitionsFromFolder runs it.
		bool loadDefinitions(const std::string& xmlPath, AssetChecks checks);

		/// Load all asset definitions from a folder recursively
		/// Scans for all *.xml files in the folder and subfolders.
		/// @param folderPath Path to the definitions folder
		/// @param checks Which checks the load runs
		/// @param onProgress Optional callback invoked with the running definition
		///        count as files load (used by the async loader to drive the splash)
		/// @return Number of definitions loaded (0 if folder not found)
		size_t loadDefinitionsFromFolder(const std::string& folderPath, AssetChecks checks, const std::function<void(int)>& onProgress = {}) {
			return loadDefinitionsFromFolders({folderPath}, checks, onProgress);
		}

		/// The same for several folders read in order as one library: a def may refer to one of another folder, and a defName
		/// in two of them is the last one's, and an error in the report as it is within one folder. No folder may lie inside
		/// another, whose files would be read twice.
		size_t loadDefinitionsFromFolders(
			const std::vector<std::string>& folderPaths, AssetChecks checks, const std::function<void(int)>& onProgress = {}
		);

		/// Get an asset definition by name
		/// @param defName The definition name (e.g., "Groundcover_Grass")
		/// @return Pointer to definition, or nullptr if not found
		const AssetDefinition* getDefinition(const std::string& defName) const;

		/// The name the player reads for `defName`: its def's <label> (which is the defName when the def writes none), or
		/// `defName` itself when no def has that name.
		[[nodiscard]] std::string labelOf(const std::string& defName) const;

		/// The definition an interned id names, or nullptr (an invalid id, or a synthetic definition).
		/// One vector read, for loops that hold ids.
		[[nodiscard]] const AssetDefinition* getDefinitionById(uint32_t id) const;

		/// The definition put down where `defName` is to be made, which becomes it once worked; null for a thing with no site.
		[[nodiscard]] const AssetDefinition* siteOf(const std::string& defName) const;

		/// The template id of a def's mesh for an instance with `traits`, building the template the
		/// first time. One template per (def, age class, variant): a simple (SVG) asset is one
		/// drawing, and groundcover renders its variants itself, so both map every traits value to
		/// variant 0. The id is stable until the next clear and is what the renderers key their
		/// GPU meshes and instanced runs by. 0 when the def is unknown or the traits are out of
		/// its range (logged). A template whose generator fails keeps its id and has no mesh.
		/// `mark` is the kind of mark the thing carries (AssetMarks.h); a def that draws that kind itself has a template
		/// of its own for it, and for any other def, or an empty kind, it is the unmarked template.
		/// Thread-safe; generation and tessellation run outside the cache lock.
		uint32_t templateId(const std::string& defName, TreeTraits traits, std::string_view mark = {});

		/// The template of a garment made of `material`: its picture by itself (figure/GarmentPicture.h), which is how it
		/// lies on the ground, at the detail levels of the figure it fits. Two alike share it. With no material, and by
		/// templateId, it is made of its usual one (figure/FigureLook.h). Any other def's is its unmarked template.
		uint32_t garmentTemplate(const std::string& defName, const std::string& material);

		/// The template of a parts def at `scalePermille` thousandths of its size: what it wrote, every length scaled, is
		/// resolved again with its drawings mapped onto the smaller faces, so its views are built as any item's are and
		/// their outlines are the width every item's are. It has layouts, views, and a silhouette as any parts template
		/// has; its def is a copy the registry keeps, named `<defName>@<scalePermille>`, with no areas and no use pose.
		/// At 1000 it is the def's own template (templateId's, with its own 0 and log). Built on first ask and kept
		/// until the definitions are cleared. 0, logged the first time and kept, for a def that is unknown or not parts,
		/// a size of 0, or parts that do not resolve at that size; 0, not logged and not kept, while no view config is
		/// loaded. Main thread only.
		uint32_t scaledPartsTemplate(const std::string& defName, uint32_t scalePermille);

		/// The kind of mark a template is drawn with; empty for an unmarked one, 0, or an id not handed out.
		[[nodiscard]] std::string templateMark(uint32_t templateId) const;

		/// The mesh of a template id at its def's reference detail level (DetailLevels.h), or nullptr for 0
		/// or a template that failed to build. Everything that isn't drawing (silhouette, reach, routing,
		/// the cull margin) reads this mesh, so it doesn't change with the camera's zoom.
		const cedar::TessellatedMesh* getTemplate(uint32_t templateId) const;

		/// The highest template id handed out since the last clear; ids run from 1 to this.
		[[nodiscard]] uint32_t templateCount() const;

		/// A template's mesh at one detail level, or why there is none, and the collision rect its
		/// generator emitted (asset:setCollisionRect).
		struct BuiltTemplate {
			std::optional<cedar::TessellatedMesh> mesh;
			std::string								 error;
			std::optional<CollisionShape>			 collision;
		};

		/// The <detailLevels> of a template's def: the densities its levels are cut for, ascending. Empty
		/// for 0 or a def without levels, whose one mesh is level 0. Valid until the next clear.
		[[nodiscard]] std::span<const float> detailLevels(uint32_t templateId) const;

		/// Builds a template's mesh at one of its def's detail levels (0 for a def without levels),
		/// uncached: getTemplate keeps the reference level's, the renderer keeps the others it draws.
		/// Touches no cache, so it runs on any thread while no load or clear runs.
		[[nodiscard]] BuiltTemplate buildTemplateLevel(uint32_t templateId, uint8_t level);

		/// getTemplate(templateId(defName, traits)).
		const cedar::TessellatedMesh* getTemplate(const std::string& defName, TreeTraits traits);

		/// A parts template's strip layout at a turn (rotatable-placed-items 8): computed from its def the first time
		/// it is asked for, on the asking thread, and kept while something asks for it between two calls of
		/// releaseUnaskedLayouts. The pointer is valid until the next releaseUnaskedLayouts or clear; a view config
		/// change (followViewConfig) updates the layout behind it in place. Null for a template that isn't a parts def's.
		[[nodiscard]] const ItemLayout* stripLayout(uint32_t templateId, uint32_t turnQuanta);

		/// The selection silhouette of a parts template at a turn (rotatable-placed-items 15, buildItemSilhouette), built
		/// on the asking thread the first time and kept with the strip layout, which this asks for. Valid until the next
		/// releaseUnaskedLayouts, view config change, or clear; null for a template that isn't a parts def's.
		[[nodiscard]] const ItemSilhouette* itemSilhouette(uint32_t templateId, uint32_t turnQuanta);

		/// Follows a change of the running view config (GameViewConfig::run) while a game runs, on the main thread,
		/// for a change of keys a running game takes (ViewConfigDifference::atLoadOnly false, which leave every
		/// layout's strips and anchors as they are): stops the silhouette prewarm; files the rebuild of each template the
		/// config draws, a parts template's (its turn-0 view) and a garment's (its picture), at the reference level, as a
		/// new mesh under the same id, keeping the one it replaces until the next clear so a pointer getTemplate gave
		/// never dangles, and drops its silhouette; works the parts templates' reach out again from nothing; and
		/// recomputes each kept strip layout in place, dropping its silhouette. The generation doesn't move: whoever keeps
		/// something measured off one of those meshes, or an item's view, follows GameViewConfig::revision itself.
		void followViewConfig();

		/// Releases every strip layout, and its silhouette, that nothing asked for since the last call. Every installed
		/// parts item asks for its layout each frame (DynamicEntityRenderSystem), which calls this first, so an item's
		/// layout stays exactly while it stands at its template and turn. A carried crate's and its item's stay longer:
		/// FigureDrawing asks again each frame for the turns one was drawn at lately.
		void releaseUnaskedLayouts();

		/// How many strip layouts were worked out since the registry was made: each first ask of a template at a turn,
		/// and each ask after its layout was released.
		[[nodiscard]] uint64_t stripLayoutsMade() const {
			std::lock_guard<std::mutex> lock(layoutMutex);
			return layoutsMade;
		}

		/// Whether a strip layout is kept for the template at the turn, without asking for it.
		[[nodiscard]] bool keepsStripLayout(uint32_t templateId, uint32_t turnQuanta) const;

		/// A template id's reference mesh and the definition it was made for, read under one lock and with no name
		/// lookup; both null for 0 or an id not handed out since the last clear.
		struct TemplateRecord {
			const cedar::TessellatedMesh* mesh = nullptr;
			const AssetDefinition*			 def = nullptr;
		};
		[[nodiscard]] TemplateRecord templateRecord(uint32_t templateId) const;

		/// Changes at every clear, when template ids start over and kept layouts are dropped: what a renderer
		/// keeps by template id or layout is stale once this moves.
		///
		/// Definitions do not change while a game runs. They are loaded before the game scene starts, and only clear,
		/// clearDefinitions, a load, and overrideGeneratorParams (asset-cli's, the asset manager's reload, and tests)
		/// replace or free them; world-sim calls none of these once its scene is up. The off-thread builds
		/// (LevelBuilder's template levels and item views, buildTemplateLevel) read a def through a pointer taken
		/// without holding any lock across the build, and rely on this: a clear while one runs would free the def it
		/// reads. An app that reloads while drawing must first stop or drain those builds.
		[[nodiscard]] uint64_t generation() const { return cacheGeneration.load(std::memory_order_acquire); }

		/// The seed a template is generated with: 0 for a def with a single variant, else the
		/// shared variantSeed hash of the def and age class name, at the variant.
		[[nodiscard]] static uint32_t generationSeed(const AssetDefinition& def, TreeTraits traits);

		/// The traits of a def's mature variant 0: a crop's Ripe class, else the age class named
		/// "mature", or the first when it has none of that name.
		[[nodiscard]] static TreeTraits matureTraits(const AssetDefinition& def);

		/// Whether every instance of the def draws in the Y-sorted upright stream (routesTall on
		/// its mature variant 0's height). Builds that template the first time.
		bool isTallDef(const std::string& defName);

		/// The farthest any drawn point of a template but groundcover reaches from its origin,
		/// times the def's largest placement scale, over every template built so far: how far
		/// from its origin an entity can draw or be clicked. Every placed static has its
		/// template built at placement, so this covers what can be on screen. A def with
		/// <detailLevels> is measured at its reference level and widened by kLevelReachMargin.
		[[nodiscard]] float maxReachMeters() const {
			return std::max(m_maxReach.load(std::memory_order_relaxed), partsReach.load(std::memory_order_relaxed));
		}

		/// The farthest any loaded def's collision shape reaches from its pivot, times the def's
		/// largest placement scale (at least 1), over every def and age class: how far from its position a
		/// placed entity's collider can stand. Kept as definitions load and their shapes are set.
		[[nodiscard]] float maxCollisionReachMeters() const { return largestCollisionReach.load(std::memory_order_relaxed); }

		/// The largest placement scale (at least 1) of any loaded def with a blocking collision shape, kept with
		/// maxCollisionReachMeters: how much a pad added around a collider can grow.
		[[nodiscard]] float maxCollidingScale() const { return largestCollidingScale.load(std::memory_order_relaxed); }

		/// Get the resolved motion (animation clips) for a def, or nullptr if it declares none.
		/// Driver pivots are resolved against the def's SVG nodes (find_node, by authored node
		/// index) into the mesh's pivot frame, so a part rotates about the right joint.
		/// Rotation amps are returned in radians, posX/posY amps in meters. Lazily loaded + cached.
		const MotionDef* getMotion(const std::string& defName);

		/// Get the cached selection silhouette for a template (MeshSilhouette.h), in the template's pivot
		/// frame: prewarmSilhouettes builds those of the selectable procedural templates ahead; any other's is
		/// built on first ask, by silhouetteOfMesh from the template mesh's triangles, or for a parts template by
		/// buildItemSilhouette at turn 0. Thread-safe (own
		/// mutex, heavy compute off-lock), safe to call from chunk workers like getTemplate.
		const AssetSilhouette* getSilhouette(uint32_t templateId);

		/// Starts building, in the background, the selection silhouettes still missing: those of the templates in
		/// `firstTemplateIds` (the placed world's) first, then those of every selectable procedural def that isn't
		/// groundcover, its mature class first and then the older classes before the younger (every tree age class and
		/// variant, every variant of a palm, pine or procedural bush), and last those of the marked templates of the defs that
		/// draw their own marks (AssetMarks.h). Returns at once: a tree's silhouette costs 47 to
		/// 157 ms (seconds in Debug), too long for the click that would first ask for it. Each one is filed in the cache
		/// as it lands; getSilhouette never waits on the work, and builds one not yet landed itself. One thread
		/// (SilhouettePrewarm says why). With nothing missing it starts no thread; with a builder for this registry
		/// generation still running it leaves that one running. Only the game asks for this, at its scene's first frame,
		/// once the world is loaded; everything else builds a silhouette on first ask.
		void prewarmSilhouettes(const std::vector<uint32_t>& firstTemplateIds = {});

		/// Whether the background silhouette builds prewarmSilhouettes started have all landed (true when none ran).
		[[nodiscard]] bool silhouettePrewarmDone() const;

		/// Stops the background silhouette builds and joins them, waiting for at most the one build in progress. Every
		/// function here that frees, changes, or adds to what a build reads calls it first; a host tearing the game down
		/// calls it before its own teardown, so no build outlives what it reads (world-sim's shutdown, the game scene's exit).
		void stopSilhouettePrewarm();

		/// Whether a template's selection silhouette is already built (by prewarmSilhouettes or an earlier getSilhouette).
		[[nodiscard]] bool hasSilhouette(uint32_t templateId) const;

		/// getSilhouette(templateId(defName, traits)).
		const AssetSilhouette* getSilhouette(const std::string& defName, TreeTraits traits);

		/// Generate an asset directly (does not cache)
		/// @param defName The definition name
		/// @param seed Random seed for generation; Lua seeds math.random from it alone
		/// @param outAsset Output generated asset
		/// @param traits The variant being generated: Lua sees variantIndex and the age class
		///        name as ageClass (nil for a def without age classes)
		/// @return true if generation succeeded
		/// @param error When given, receives why a failed generation failed
		/// @param level The def's detail level to cut for (Lua sees its density as detailPxPerMeter, nil
		///        for a def without levels); the reference level when left out
		/// @param mark The kind of mark it is drawn with (Lua sees it as mark, nil when empty)
		bool generateAsset(
			const std::string&	   defName,
			uint32_t			   seed,
			GeneratedAsset&		   outAsset,
			TreeTraits			   traits = {},
			std::string*		   error = nullptr,
			std::optional<uint8_t> level = std::nullopt,
			std::string_view	   mark = {}
		);

		/// A pixel density that keeps every path, whatever its setLod threshold.
		static constexpr float kFullDetail = std::numeric_limits<float>::infinity();

		/// Build an uncached tessellated mesh for an asset at a given seed.
		/// Simple assets ignore the seed (one drawing) but for an SVG ground def, where it picks the
		/// variant; procedural assets use it to select a form (vary the seed to sample the generator's range).
		/// This is the single shared "defName + seed -> mesh" entry point.
		/// For callers that draw one mesh. An asset over the 65535 vertices a mesh can index
		/// needs several, and that fails here (logged); use buildMeshes for those.
		/// @param pixelsPerMeter As buildMeshes'.
		/// @return true if a non-empty mesh was produced
		bool buildMesh(const std::string& defName, uint32_t seed, cedar::TessellatedMesh& outMesh, float pixelsPerMeter = kFullDetail);

		/// buildMesh for assets of any size: the tessellated paths are packed into as many
		/// meshes as it takes to keep each under 65535 vertices (16-bit indices), in path order.
		/// A single path that alone tessellates past that is dropped with a warning.
		/// A ground tile comes back wrapped: a path crossing an edge of its [0, period] square is
		/// repeated where it crosses into, so the meshes clipped to that square are the seamless tile.
		/// @param pixelsPerMeter Screen density to build for. A path that called setLod(n), or a
		///        ground SVG's shape under data-lod="n", is kept only when n <= this; the default
		///        keeps all of them. A def with <detailLevels> is cut for the level this density
		///        draws (detailLevelFor), its reference level by default. Other simple assets are
		///        always one drawing, whatever the density.
		/// @param mark The kind of mark it is drawn with (AssetMarks.h), unmarked when empty or a kind it doesn't draw.
		/// @return true if at least one non-empty mesh was produced
		bool buildMeshes(
			const std::string&				   defName,
			uint32_t							   seed,
			std::vector<cedar::TessellatedMesh>& outMeshes,
			float								   pixelsPerMeter = kFullDetail,
			std::string_view					   mark = {}
		);

		/// The path half of buildMeshes, for callers that want several densities from one generator
		/// run or SVG read: the seed's paths, each tessellated once (a ground tile's wrapped, as
		/// above), so outPaths.meshesAt(d) is what buildMeshes returns at d. An SVG ground def's seed
		/// picks its variant's SVG, seed modulo their count (GroundSvg.h reads it). Safe to call from
		/// several threads at once while no load or clear runs: each call runs its own generator
		/// (a fresh Lua state for a script) or reads its own SVG, and touches no cache.
		/// @param maxPixelsPerMeter The finest density meshesAt will be asked for; paths that need
		///        more aren't tessellated.
		/// @param error When given, receives why it returned false
		/// @return false when the def is neither procedural nor a ground tile, its generator fails, or
		///         its SVG breaks a ground SVG rule (logged)
		bool buildPaths(
			const std::string& defName,
			uint32_t		   seed,
			TessellatedPaths&  outPaths,
			float			   maxPixelsPerMeter = kFullDetail,
			std::string_view   mark = {},
			std::string*	   error = nullptr
		);

		/// Which defs one of the render smoke's checks below is for; empty for every def.
		using DefFilter = std::function<bool(const AssetDefinition&)>;

		/// Adds an error to `report` for each age class of a procedural def whose generator emits a
		/// different collision rect for two of its variants: the rect is per age class, so it may not
		/// depend on the variant. A def without <ageClasses> is one implicit class 0 of variantCount
		/// variants. Generates variants 0 and 1 of each class that has two or more; runs a
		/// generator, so it is for the render smoke, not for load.
		void checkCollisionVariantIndependence(ValidationReport& report, const DefFilter& isWanted = {});

		/// Builds every template (each age class and variant) of each def with <detailLevels> at every
		/// level, in parallel, and adds an error to `report` for a def with no level at
		/// kReferencePixelsPerMeter, for a def's first level whose generator fails (an oversize mesh
		/// included), after which the def is checked no further, and for a level whose collision rect
		/// differs from the reference level's, or whose reach is past kLevelReachMargin times the
		/// reference level's. For the render smoke, not for load.
		void checkDetailLevels(ValidationReport& report, const DefFilter& isWanted = {});

		/// Runs each procedural def's generator for what neither the load nor checkDetailLevels reports on, in parallel: every
		/// variant of a def without <ageClasses> or <detailLevels>, every kind of mark a def draws at each of its levels, and
		/// each groundcover seed. Adds an error to `report` for a def's first that fails. Ground defs aren't run: their seeds
		/// are the ground tile baker's. For the render smoke, not for load.
		void checkGeneratorRuns(ValidationReport& report, const DefFilter& isWanted = {});

		/// Writes `params` over a def's generator params, as if its XML said so, and drops every built
		/// template, silhouette and motion so nothing built from the old params is drawn (template ids
		/// start over). For a tool run that draws one def with changed params; the def's collision rects
		/// stay as loaded.
		void overrideGeneratorParams(const std::string& defName, const std::vector<std::pair<std::string, std::string>>& params);

		/// Where a def's generator script is on disk: its scriptPath, with @shared/ resolved against
		/// the shared scripts folder. Empty when the def names no script, or a @shared/ one with no
		/// folder set (logged).
		[[nodiscard]] std::filesystem::path resolveScriptPath(const AssetDefinition& def) const;

		/// Whether a def names a generator script that isn't there, which AssetValidator reports for a load of a folder, or one
		/// the game may not open, which the load reports.
		[[nodiscard]] bool scriptMissing(const AssetDefinition& def) const;

		/// The same for a script path as a def of `folder` writes it.
		[[nodiscard]] std::filesystem::path resolveScript(const std::string& written, const std::filesystem::path& folder) const;

		/// Spreads every <cover> once over every figure that can lie under it, so a script that fails is an error
		/// against its item at load and not a sleeper with no cover in a game.
		void checkCovers();

		/// A <usePose> whose motion is a seated clip of a figure names the part he sits on (`on`): his mesh is cut
		/// among the item's strips at that part's height, and without it he would sit on the ground inside the item.
		void checkSeats();

		/// Checks each named crop against the items it names and the stages it draws, and measures its stand. A crop
		/// that fails is an error in the validation report and keeps no <cultivation>.
		void checkCrops(const std::vector<std::string>& defNames);

		/// The folder of Lua files that run before every generator: lib/ in the shared scripts folder.
		/// Empty when no shared scripts folder is set.
		[[nodiscard]] std::filesystem::path preludeDir() const;

		/// Clear all loaded definitions and cached templates
		void clear();

		/// Get all loaded definition names
		std::vector<std::string> getDefinitionNames() const;

		/// Validation report from the most recent loadDefinitionsFromFolders.
		/// Produced at load time; shared by the game (launch) and the Asset Manager.
		[[nodiscard]] const ValidationReport& getValidationReport() const { return m_validationReport; }

		// --- Asynchronous loading (for a non-blocking splash) ---

		/// loadDefinitionsFromFolders on a background worker thread. Definitions are not
		/// safe to read until isLoadComplete() returns true. Only one async load may
		/// run at a time; a prior one is joined first. `afterDefinitions` runs on the worker once the
		/// definitions and their id index are in, before isLoadComplete() turns true, so whatever it
		/// loads is read under the same completion guarantee.
		void beginLoadAsync(const std::vector<std::string>& folderPaths, AssetChecks checks, std::function<void()> afterDefinitions = {});

		/// Progress of the most recent beginLoadAsync (atomics; safe to poll).
		[[nodiscard]] const LoadProgress& loadProgress() const { return m_loadProgress; }

		/// True once an async load has finished and definitions are safe to read.
		[[nodiscard]] bool isLoadComplete() const { return m_loadProgress.done.load(std::memory_order_acquire); }

		// --- Entity Placement System API ---

		/// Get all defNames that belong to a group
		/// @param groupName The group name (e.g., "trees", "flowers")
		/// @return Vector of defNames (empty if group doesn't exist)
		[[nodiscard]] std::vector<std::string> getGroupMembers(const std::string& groupName) const;

		/// Get all group names in the registry
		/// @return Vector of all group names
		[[nodiscard]] std::vector<std::string> getGroups() const;

		/// Check if a group exists
		/// @param groupName The group name to check
		/// @return true if any asset declares membership in this group
		[[nodiscard]] bool hasGroup(const std::string& groupName) const;

		/// Set the path to shared scripts folder (for @shared/ prefix resolution)
		/// @param path Path to the shared scripts folder (should be absolute for reliable resolution)
		void setSharedScriptsPath(const std::filesystem::path& path);

		/// The mark kinds' ids marks.xml declares (readMarkKindIds), which a load checks the marks the art draws against;
		/// none leaves them unchecked.
		void setMarkKinds(std::optional<std::vector<std::string>> kinds) { m_markKinds = std::move(kinds); }

		// --- String Interning API (for memory-efficient entity storage) ---

		/// Get the numeric ID for a defName (for memory-efficient storage)
		/// @param defName The definition name
		/// @return ID (0 if not found - 0 is reserved as invalid ID)
		[[nodiscard]] uint32_t getDefNameId(const std::string& defName) const;

		/// Get the defName string for a numeric ID
		/// @param id The ID returned by getDefNameId
		/// @return Reference to the defName string, or empty string if invalid
		[[nodiscard]] const std::string& getDefName(uint32_t id) const;

		/// Get all capability types for a defName by ID (for capability indexing)
		/// Returns a bitmask where bit N is set if capability N is present. 16-bit because there are
		/// 11 capability types (Edible..Sittable); Storage (bit 8) and those after it overflow a uint8_t.
		/// @param id The defName ID
		/// @return Capability bitmask (0 if not found)
		[[nodiscard]] uint16_t getCapabilityMask(uint32_t id) const;

		/// Check if a defName ID has a specific capability
		[[nodiscard]] bool hasCapability(uint32_t id, CapabilityType capability) const;

		/// Every item that is edible in an inventory, sorted by name so a scan over it picks the same
		/// item on every platform. Kept with the definitions: cleared and rebuilt with them.
		[[nodiscard]] const std::vector<std::string>& edibleItemNames() const { return m_edibleItemNames; }

		/// The ids of edibleItemNames(), ascending. Kept with the definitions: cleared and rebuilt with them.
		[[nodiscard]] const std::vector<uint32_t>& edibleItemIds() const { return m_edibleItemIds; }

		/// Ids of the harvestable definitions whose harvest yields the item `yieldDefNameId`, ascending;
		/// empty when none does. Kept with the definitions: cleared and rebuilt with them.
		[[nodiscard]] const std::vector<uint32_t>& harvestablesYielding(uint32_t yieldDefNameId) const;

		/// Mass of one unit of an item, in kilograms. Returns 1.0 for unknown/non-item defs
		/// so carry-weight math always has a sane positive divisor.
		[[nodiscard]] float getItemMassKg(const std::string& defName) const;

		/// getItemMassKg by interned id: one vector read.
		[[nodiscard]] float itemMassKg(uint32_t id) const;

		/// The id of the item a harvestable definition yields; 0 when it yields nothing. Kept with the
		/// definitions: cleared and rebuilt with them.
		[[nodiscard]] uint32_t harvestYieldId(uint32_t id) const;

		/// Does harvesting this definition yield an item that is edible in an inventory?
		[[nodiscard]] bool yieldsEdible(uint32_t id) const;

		/// Tool type an item provides (e.g. "Axe"), or empty if it is not a tool.
		[[nodiscard]] const std::string& getToolType(uint32_t id) const;

		/// Register a synthetic definition for a thing with no asset, such as the shore
		/// These don't have XML definitions but need to participate in the capability system.
		/// @param defName The definition name (e.g., "Terrain_Shore")
		/// @param capabilityMask Bitmask of capabilities
		/// @return The name's defNameId, never 0: a new one, or the one it already has. A definition loaded under the
		/// name keeps its own capabilities.
		uint32_t registerSyntheticDefinition(const std::string& defName, uint16_t capabilityMask);

		/// The id of "Terrain_Shore", the land beside water one drinks and washes from. Loading the definitions registers it,
		/// before there is anything to place: placement's workers look names up with no lock, so none may be added while they
		/// run. This adds it only where none were loaded, as in a test.
		uint32_t shoreDefNameId();

		/// Get the total number of capability types (Edible..Huntable)
		static constexpr size_t kCapabilityTypeCount = 12;

#ifdef DEVELOPMENT_BUILD
		/// Lookups keyed by a definition name (getDefinition, getDefNameId) while counting is on. Tests
		/// switch it on to show a decision's name lookups don't grow with what the colonist remembers.
		[[nodiscard]] uint64_t nameLookups() const { return m_nameLookups.load(std::memory_order_relaxed); }
		void				   countNameLookups(bool on) { m_countingNameLookups.store(on, std::memory_order_relaxed); }
#endif

		// --- Testing API ---

		/// Register an asset definition programmatically (for testing)
		/// @param def The asset definition to register
		void registerTestDefinition(AssetDefinition def);

		/// Clear all registered definitions (for testing cleanup)
		void clearDefinitions();

	  private:
		AssetRegistry() = default;
		~AssetRegistry();

		/// Build group index from loaded definitions
		void buildGroupIndex();

		/// Build string interning index from loaded definitions
		void buildDefNameIndex();

		struct TemplateKey {
			std::string defName;
			TreeTraits	traits;
			std::string mark; // empty: unmarked
			std::string material; // a garment's; empty for any other def

			bool operator==(const TemplateKey&) const = default;
		};
		struct TemplateKeyHash {
			size_t operator()(const TemplateKey& key) const;
		};

		/// A template: its key's def and traits, and its reference level's mesh. The level is not part of
		/// the key; a template has a mesh at every level of its def, built on request (buildTemplateLevel).
		struct TemplateEntry {
			const AssetDefinition*					 def = nullptr;
			TreeTraits								 traits;
			std::string								 mark;
			std::string								 material;
			// On the heap, so a pointer getTemplate gave stays valid until the next clear: a view config change files the
			// rebuild of a parts template or a garment's as a new mesh and keeps the one it replaces
			// (retiredTemplateMeshes).
			std::unique_ptr<const cedar::TessellatedMesh> mesh;
			bool									 defTall = false;
		};

		/// The traits a template of `def` is keyed by (see templateId), or nullopt when out of range.
		[[nodiscard]] static std::optional<TreeTraits> templateTraits(const AssetDefinition& def, TreeTraits traits);

		/// Generates and tessellates one template at one detail level, drawn with the mark `mark` (empty: unmarked), or a
		/// garment's made of `material`. Touches no cache, so it runs on any thread.
		[[nodiscard]] BuiltTemplate buildTemplate(const AssetDefinition& def, TreeTraits traits, uint8_t level, std::string_view mark, const std::string& material = {});

		/// Files a built template under its key and returns its id; when another thread filed the
		/// key first, that one's id. Resolves the def's routing first, outside the lock.
		uint32_t insertTemplate(const AssetDefinition& def, TreeTraits traits, std::string_view mark, BuiltTemplate built, const std::string& material = {});

		/// Parses one XML file into `definitions`, appending the names it defined to `loadedNames`.
		/// Runs the per-def collision passes that need no age classes; leaves each aged def's
		/// templates and rects to prewarmTreeVariants.
		bool parseDefinitions(const std::string& xmlPath, AssetChecks checks, std::vector<std::string>& loadedNames);

		/// Reads a parts def's parts (PartsAsset.h), runs its parts script, and resolves and checks them into
		/// `def`, with what fails in the validation report. The derived collider is admitted with the rest.
		void loadParts(const pugi::xml_node& defNode, const std::filesystem::path& folder, AssetDefinition& def, AssetChecks checks);

		/// Builds every variant of each named def with age classes, unmarked and with each mark the def draws
		/// (AssetMarks.h), at its reference detail level (the default view's; the renderer requests the others as the
		/// camera needs them), in parallel, before the first chunk or mark asks for one. A def's first variant to fail
		/// (one over kMaxMeshVertices does) is an error in the validation report (under a mark, only checkGeneratorRuns
		/// reports it), and those after it get no template here.
		/// Each class's collision rect is taken from its variant 0 (unless the def authors one).
		/// Both load entry points end here, so a def is complete however it was loaded.
		void prewarmTreeVariants(const std::vector<std::string>& defNames);

		/// Whether the game may open the file a def names (NamedFiles.h). One it may not is an error naming the def and the
		/// file, and the def is kept without the name, so nothing later opens it.
		[[nodiscard]] bool mayOpen(const std::string& defName, const char* field, const NamedFiles::Args& named);

		/// Reads the kinds of mark a just-loaded def draws (its SVG's mark groups, with its generator's <marks>), and reports
		/// marks on a def that draws none, stray ids in a mark group, and kinds marks.xml lacks.
		void checkMarks(AssetDefinition& def);

		/// Admits the named defs' collision shapes as they stand: a polygon the nav mesh can't take (a
		/// crossing, a point spacing or edge gap under 3 mm rounded at the def's smallest scale, no area) is an
		/// error in the validation report naming the def and is dropped, a clockwise one is turned
		/// counter-clockwise; then raises maxCollisionReachMeters to cover the shapes that stay.
		void admitCollisionShapes(const std::vector<std::string>& defNames);

		/// Drops every template, silhouette, and resolved motion.
		void clearCaches();

		std::unordered_map<std::string, AssetDefinition> definitions;

		NamedFiles namedFiles; ///< the running load's

		/// What each parts def wrote, after its parts script, and the folder its drawings are read from: what
		/// scaledPartsTemplate resolves again at another size.
		struct PartsSource {
			PartsAuthored		  authored;
			std::filesystem::path folder;
		};
		std::unordered_map<std::string, PartsSource> partsSources;
		/// The defs scaledPartsTemplate made, by their names; null for one that did not resolve.
		std::unordered_map<std::string, std::unique_ptr<AssetDefinition>> scaledPartsDefs;

		// Templates by id - 1. unique_ptr keeps each entry's address stable while the vector grows,
		// so getTemplate's pointer outlives the lock. Guarded by templateCacheMutex, which getTemplate
		// holds only to look up or insert: chunk workers and the render thread both ask.
		std::unordered_map<TemplateKey, uint32_t, TemplateKeyHash> m_templateIds;
		std::vector<std::unique_ptr<TemplateEntry>>				m_templates;
		mutable std::mutex										templateCacheMutex;
		std::vector<std::unique_ptr<const cedar::TessellatedMesh>> retiredTemplateMeshes; // until the next clear
		std::atomic<float>										m_maxReach{0.0F}; // every template but parts templates'
		std::atomic<float>										partsReach{0.0F}; // parts templates', at every turn, under the running view config
		std::atomic<float>										largestCollisionReach{0.0F};
		std::atomic<float>										largestCollidingScale{0.0F};

		// Strip layouts by (template id, turn quanta), each kept at a stable address with its silhouette once one is
		// asked for. An id released by releaseUnaskedLayouts is handed out again, so ids stay below the most layouts
		// ever kept at once. Guarded separately.
		struct KeptLayout {
			ItemLayout						layout;
			std::unique_ptr<ItemSilhouette> silhouette;
			bool							asked = true; // since the last releaseUnaskedLayouts
		};
		std::unordered_map<uint64_t, uint32_t>	 layoutIds; // into layouts
		std::vector<std::unique_ptr<KeptLayout>> layouts;	// null where an id was released
		std::vector<uint32_t>					 freeLayoutIds;
		uint64_t								 layoutsMade = 0;
		mutable std::mutex						 layoutMutex;

		/// The kept layout of (template, turn), made the first time and marked asked; null for a template that isn't
		/// a parts def's. Takes layoutMutex.
		KeptLayout* keptLayout(uint32_t templateId, uint32_t turnQuanta);
		std::atomic<uint64_t>					 cacheGeneration{0};

		// Resolved motion per def (empty MotionDef = "resolved, has none"). Guarded separately.
		std::unordered_map<std::string, MotionDef> m_motionCache;
		mutable std::mutex						   m_motionCacheMutex;

		/// The def's motion with its pivots found in its drawing; empty when it has none or the drawing can't be read (an
		/// error of its svgPath). `report` gets each thing wrong in it once.
		[[nodiscard]] MotionDef resolveMotion(const AssetDefinition& def, ValidationReport& report) const;

		// Lazily-computed selection silhouette per template id. Guarded separately; the union of the
		// template mesh's triangles runs off-lock (like getMotion), the cache lock is held only
		// to check/insert.
		std::unordered_map<uint32_t, AssetSilhouette> m_silhouetteCache;
		mutable std::mutex							  m_silhouetteCacheMutex;

		// Group index: group name → list of defNames that belong to it
		std::unordered_map<std::string, std::vector<std::string>> groupIndex;

		// String interning: defName ↔ ID mapping for memory-efficient storage
		// ID 0 is reserved as "invalid/not found"
		std::unordered_map<std::string, uint32_t> m_defNameToId;
		std::vector<std::string>				  m_idToDefName; // Index 0 = empty string (invalid)

		// Pre-computed capability masks by ID (for O(1) capability checks). 16-bit: 10 capability types.
		std::vector<uint16_t> m_capabilityMasks;

		// Sorted names of the inventory-edible definitions; see edibleItemNames().
		std::vector<std::string> m_edibleItemNames;
		std::vector<uint32_t>	 m_edibleItemIds;

		// Definition by interned id, beside m_idToDefName; nullptr for id 0 and synthetic definitions.
		// Node addresses in `definitions` are stable, so these stay valid until a definition is erased.
		std::vector<const AssetDefinition*> m_idToDefinition;

		// Yield id -> ascending ids of the harvestables that yield it. A yield not yet defined is given
		// its id when the first harvestable naming it is filed, and keeps it once it is defined.
		std::vector<std::vector<uint32_t>> m_harvestablesByYieldId;

		// Harvestable id -> the id of its yield, 0 for anything else; see harvestYieldId().
		std::vector<uint32_t> m_harvestYieldIds;

		/// File `id` under its harvest yield (if any), keeping the list ascending.
		void indexHarvestYield(const AssetDefinition& def, uint32_t id);
		/// The id interned for `defName`, interning it (no definition, no capabilities) when it has none.
		uint32_t internName(const std::string& defName);

		/// What PlacedEntity::defNameId holds.
		static constexpr uint32_t kMostDefNames = std::numeric_limits<uint16_t>::max();

		// Path to shared scripts folder (for @shared/ prefix resolution)
		std::filesystem::path m_sharedScriptsPath;
		std::optional<std::vector<std::string>> m_markKinds;

		// Validation report from the most recent loadDefinitionsFromFolder
		ValidationReport m_validationReport;

		// Asynchronous load worker + its progress
		LoadProgress m_loadProgress;
		std::thread	 m_loadThread;

#ifdef DEVELOPMENT_BUILD
		// Chunk workers look names up from several threads. Off, each lookup only loads a flag nothing
		// writes, so its cache line stays shared; the counter's line is written only while a test counts.
		std::atomic<bool>			  m_countingNameLookups{false};
		mutable std::atomic<uint64_t> m_nameLookups{0};
#endif

		// A template's silhouette (silhouetteOfMesh, or a parts template's item silhouette at turn 0); touches no cache.
		[[nodiscard]] AssetSilhouette buildSilhouette(uint32_t templateId);

		std::function<void(const std::stop_token&)> m_silhouettePrewarmHold;
		mutable std::mutex							m_silhouettePrewarmMutex; // guards the two below
		uint64_t									m_silhouettePrewarmGeneration = 0; // the generation it was started for
		std::atomic<uint32_t>						m_silhouettesFiledInBackground{0}; // read by tests

		// Tests hold a background build and count what it filed.
		friend struct SilhouettePrewarmTestAccess;
		void setSilhouettePrewarmHold(std::function<void(const std::stop_token&)> hold);
		// Last, so it is stopped and joined before every member it reads is destroyed.
		std::unique_ptr<SilhouettePrewarm> m_silhouettePrewarm;
	};

} // namespace assets
