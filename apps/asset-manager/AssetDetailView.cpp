#include "AssetDetailView.h"
#include "GroundBakeView.h"
#include "PaneFacts.h"
#include "PartsListView.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/figure/FigureDef.h>
#include <assets/ConstructionRegistry.h>
#include <assets/ItemView.h>
#include <assets/PartsAsset.h>
#include <assets/PartsList.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <sitka/input/InputTypes.h>
#include <theme/Tokens.h>
#include <sitka/Context.h>
#include <sitka/components/Badge.h>
#include <sitka/components/Button.h>
#include <sitka/components/Checkbox.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/components/TextInput.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Tokens.h>
#include <world/rendering/ItemViewDrawing.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace asset_manager {

	namespace {

		constexpr float kPad = 16.0F;
		constexpr float kGap = 12.0F;
		constexpr float kInfoWidth = 360.0F;
		constexpr float kStageNameWidth = 72.0F;
		constexpr float kStagePad = 4.0F;
		// A garment's picture at the height a list shows it, and large enough to see its shapes.
		constexpr float kListPicture = 20.0F;
		constexpr float kLargePicture = 96.0F;

		// A parts def's preview steps and its sheet are the placement tool's angle step.
		constexpr uint32_t kStepDegrees = 15;
		constexpr uint32_t kQuantaPerDegree = 100;
		constexpr uint32_t kSheetCount = 360 / kStepDegrees;
		constexpr uint32_t kSheetColumns = 12;

		std::string degreesText(uint32_t turnQuanta) {
			return std::format("{:.2f}", static_cast<double>(turnQuanta) / kQuantaPerDegree);
		}

		std::string counted(size_t count, const char* noun) {
			return std::format("{} {}{}", count, noun, count == 1 ? "" : "s");
		}

		/// Where an area's shape came from, as written, its sizes in metres (the list's heading says so, so no value is
		/// parted from its unit by a wrap).
		std::string shapeSource(const assets::AuthoredAreaShape& shape) {
			using Kind = assets::AuthoredAreaShape::Kind;
			const std::string span = pointText(shape.minX, shape.minY) + " to " + pointText(shape.maxX, shape.maxY);
			switch (shape.kind) {
				case Kind::Around:
					return "around, the collider grown " + meters(shape.distanceMeters);
				case Kind::Margin:
					return "margin " + meters(shape.distanceMeters);
				case Kind::Circle:
					return "circle " + pointText(shape.x, shape.y) + " radius " + meters(shape.radius);
				case Kind::Rect:
					return "rect " + span;
				case Kind::Drawing:
					return "drawing " + shape.file + " over " + span;
			}
			return {};
		}

		sitka::Layout row(float gap) {
			return {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Row, .gap = gap, .alignItems = sitka::AlignItems::Center, .flexShrink = 0.0F};
		}

		std::string readFile(const std::filesystem::path& path) {
			std::ifstream file(path, std::ios::binary);
			if (!file) {
				return "(could not read " + path.string() + ")";
			}
			std::ostringstream ss;
			ss << file.rdbuf();
			std::string content = ss.str();
			content.erase(std::remove(content.begin(), content.end(), '\r'), content.end());
			return content;
		}

		std::string fmtFloat(float v) {
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%g", static_cast<double>(v));
			return buf;
		}

		std::string toUpper(std::string s) {
			for (auto& c : s) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			return s;
		}

		sitka::Layout flex(sitka::FlexDirection direction, float gap, float grow = 0.0F) {
			return {.display = sitka::Display::Flex, .flexDirection = direction, .gap = gap, .flexGrow = grow};
		}

		// A column shrinks its children down to nothing, text included, so what must keep its height
		// doesn't shrink, and the part that scrolls or stretches takes up the difference.
		const sitka::Layout kKeepHeight{.flexShrink = 0.0F};
		const sitka::Layout kHug{.flexShrink = 0.0F, .alignSelf = sitka::AlignItems::Start};

	} // namespace

	AssetDetailView::AssetDetailView(const Args& args)
		: coordinateSystem(args.coordinateSystem) {}

	void AssetDetailView::onMount() {
		build();
	}

	void AssetDetailView::setAsset(const std::string& name) {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(name);
		if (name != defName) {
			partsLevel.reset(); // each asset opens at its own finest level
			partsPick.reset();
		}
		defName = def != nullptr ? name : std::string();
		procedural = def != nullptr && def->assetType == assets::AssetType::Procedural;
		parts = def != nullptr && def->assetType == assets::AssetType::Parts && def->parts != nullptr;
		ground = def != nullptr && def->role == assets::AssetRole::Ground;
		variantBase = procedural ? 1U : 0U; // an SVG ground def's seed is its variant, so it starts at the first SVG
		if (getContext() != nullptr) {
			build();
		}
	}

	void AssetDetailView::build() {
		if (content.get() != nullptr) {
			removeChild(content);
		}
		variants = {};
		tiling = {};
		largePreview = {};
		sheetPreviews.clear();
		partsList = {};
		turnEntry = {};
		content = addChild<sitka::Component>({
			.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .padding = kPad},
		});
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (def == nullptr) {
			content.addChild<sitka::Text>(
				{.layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = "Select an asset from the tree"}
			);
			return;
		}

		const std::string category = def->baseFolder.empty() ? "asset" : def->baseFolder.parent_path().filename().string();
		content.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::label, .text = toUpper(category)});
		content.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::text::title, .text = defName});
		content.addChild<sitka::Badge>({
			.layout = kHug,
			.label = parts ? "PARTS" : procedural ? "PROCEDURAL" : def->figure != nullptr ? "FIGURE" : def->garment != nullptr ? "GARMENT" : "SIMPLE",
			.tone = parts ? sitka::Tone::Default : procedural ? sitka::Tone::Accent : sitka::Tone::Info,
		});

		if (parts) {
			// The pick is held by name and placement, and found again in the def as it is now: a reload may have moved the
			// picked part or placement, taken it away, or left the part out of the item.
			if (!pickedRow().has_value()) {
				partsPick.reset();
			}
			sitka::Ref<sitka::Component> columns = content.addChild<sitka::Component>({.minSize = {sitka::kAuto, 0.0F}, .layout = flex(sitka::FlexDirection::Row, 20.0F, 1.0F)});
			partsPreview(columns.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, kGap, 1.0F)}));
			partsInfo(columns.addChild<sitka::Component>({
				.id = "am_parts_info",
				.size = {kInfoWidth, sitka::kAuto},
				// Room on the right for the scrollbar, so wrapped text never runs under it.
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .padding = {0.0F, kGap, 0.0F, 0.0F}},
				.overflow = sitka::Overflow::Scroll,
				.pointerEvents = sitka::PointerEvents::Auto,
			}));
			return;
		}

		if (def->figure != nullptr) {
			sitka::Ref<FigurePreview> figure = content.addChild<FigurePreview>({
				.minSize = {sitka::kAuto, 0.0F},
				.layout = {.flexGrow = 1.0F},
				.defName = defName,
				.state = figureState,
				.factsWidth = kInfoWidth,
				.onChange = [this](const FigurePreviewState& state) { figureState = state; },
			});
			issues(figure.get()->factsColumn());
			definitionWell(figure.get()->factsColumn(), false);
			return;
		}

		if (ground) {
			content.addChild<sitka::SegmentedControl>({
				.id = "am_ground_mode",
				.layout = kHug,
				.options = {"Vectors", "Bake"},
				.selected = bakeMode ? 1 : 0,
				.controlSize = sitka::ControlSize::Sm,
				.onChange =
					[this](int index) {
						bakeMode = index == 1;
						build();
					},
			});
			if (bakeMode) {
				content.addChild<GroundBakeView>({
					.id = "am_ground_bake",
					.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .flexGrow = 1.0F},
					.overflow = sitka::Overflow::Scroll,
					// A container passes the pointer through by default, and then the wheel only scrolls over its text.
					.pointerEvents = sitka::PointerEvents::Auto,
					.defName = defName,
					.coordinateSystem = coordinateSystem,
				});
				return;
			}
		}

		sitka::Ref<sitka::Component> columns = content.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, 20.0F, 1.0F)});
		preview(columns.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, kGap, 1.0F)}));
		if (def->garment != nullptr) {
			garmentInfo(columns.addChild<sitka::Component>({
				.id = "am_garment_info",
				.size = {kInfoWidth, sitka::kAuto},
				// Room on the right for the scrollbar.
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .padding = {0.0F, kGap, 0.0F, 0.0F}},
				.overflow = sitka::Overflow::Scroll,
				.pointerEvents = sitka::PointerEvents::Auto,
			}));
			return;
		}
		info(columns.addChild<sitka::Component>({.size = {kInfoWidth, sitka::kAuto}, .layout = flex(sitka::FlexDirection::Column, kGap)}));
	}

	// One framed thumbnail, or six in a 2x3 grid under Randomize; the collider over the first. A ground
	// tile, procedural or SVG, puts the first variant, tiled 3x3, to the left of the grid.
	void AssetDetailView::preview(sitka::Ref<sitka::Component> column) {
		if (assets::AssetRegistry::Get().getDefinition(defName)->cultivation.has_value()) {
			stages(column);
			return;
		}
		// A def that draws its own marks shows each beside its normal look, one at a time.
		const std::vector<std::string>& marks = assets::AssetRegistry::Get().getDefinition(defName)->marks;
		if (!marks.empty()) {
			std::vector<std::string> options{"Unmarked"};
			options.insert(options.end(), marks.begin(), marks.end());
			const auto picked = std::ranges::find(marks, markPick);
			column.addChild<sitka::SegmentedControl>({
				.id = "am_mark",
				.layout = kHug,
				.options = options,
				.selected = picked == marks.end() ? 0 : 1 + static_cast<int>(picked - marks.begin()),
				.controlSize = sitka::ControlSize::Sm,
				.onChange =
					[this, options](int index) {
						markPick = index == 0 ? std::string() : options[static_cast<std::size_t>(index)];
						applyVariantSeeds();
					},
			});
		}
		const auto cell = [this](sitka::Ref<sitka::Component> parent, int index) {
			sitka::Ref<sitka::Rectangle> frame =
				parent.addChild<sitka::Rectangle>({.layout = {.padding = 8.0F, .flexGrow = 1.0F}, .style = sitka::styles::inset});
			variants[static_cast<std::size_t>(index)] = frame.addChild<AssetThumbnail>({
				.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
				.animated = true,
				.collider = index == 0 && !ground && assets::AssetRegistry::Get().getDefinition(defName)->garment == nullptr,
				.coordinateSystem = coordinateSystem,
			});
		};
		if (!procedural && !ground) {
			// A def with a motion picks which clip plays. A clip written again for one side ("work_left" beside
			// "work") is the same pick: the preview plays the one for the side the def is drawn from.
			std::vector<std::string> clips;
			if (const assets::MotionDef* motion = assets::AssetRegistry::Get().getMotion(defName)) {
				for (const assets::MotionClip& clip : motion->clips) {
					const std::size_t side = clip.name.rfind('_');
					if (side == std::string::npos || motion->findClip(std::string_view(clip.name).substr(0, side)) == nullptr) {
						clips.push_back(clip.name);
					}
				}
			}
			if (clips.size() > 1) {
				const auto picked = std::ranges::find(clips, clipPick);
				column.addChild<sitka::SegmentedControl>({
					.id = "am_motion_clip",
					.layout = kHug,
					.options = clips,
					.selected = picked == clips.end() ? 0 : static_cast<int>(picked - clips.begin()),
					.controlSize = sitka::ControlSize::Sm,
					.onChange =
						[this, clips](int index) {
							clipPick = clips[static_cast<std::size_t>(index)];
							if (AssetThumbnail* thumb = variants[0].get()) {
								thumb->setClip(clipPick);
							}
						},
				});
			}
			cell(column, 0);
			if (AssetThumbnail* thumb = variants[0].get()) {
				thumb->setClip(clips.empty() || std::ranges::find(clips, clipPick) != clips.end() ? clipPick : clips.front());
			}
		} else {
			column.addChild<sitka::Button>({.layout = kHug, .label = "Randomize", .controlSize = sitka::ControlSize::Sm, .onPress = [this] {
											 randomize();
										 }});
			sitka::Ref<sitka::Component> grid = column;
			if (ground) {
				sitka::Ref<sitka::Component> row = column.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, kGap, 1.0F)});
				sitka::Ref<sitka::Rectangle> frame =
					row.addChild<sitka::Rectangle>({.layout = {.padding = 8.0F, .flexGrow = 2.0F}, .style = sitka::styles::inset});
				tiling = frame.addChild<AssetThumbnail>(
					{.size = {sitka::percent(100.0F), sitka::percent(100.0F)}, .tiles = 3, .coordinateSystem = coordinateSystem}
				);
				grid = row.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, kGap, 1.0F)});
			}
			for (int row = 0; row < 3; ++row) {
				sitka::Ref<sitka::Component> pair = grid.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, kGap, 1.0F)});
				cell(pair, row * 2);
				cell(pair, (row * 2) + 1);
			}
		}
		applyVariantSeeds();
	}

	// A crop's age classes, a row each as the def lists them, with every variant.
	void AssetDetailView::stages(sitka::Ref<sitka::Component> column) {
		const std::vector<assets::AgeClass>& ageClasses = assets::AssetRegistry::Get().getDefinition(defName)->ageClasses;
		const uint16_t						 columns = std::ranges::max(ageClasses, {}, &assets::AgeClass::variants).variants;
		for (std::size_t ageClass = 0; ageClass < ageClasses.size(); ++ageClass) {
			const assets::AgeClass&		 stage = ageClasses[ageClass];
			sitka::Ref<sitka::Component> line = column.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, kGap, 1.0F)});
			line.addChild<sitka::Text>(
				{.size = {kStageNameWidth, sitka::kAuto}, .layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = stage.name}
			);
			for (uint16_t variant = 0; variant < columns; ++variant) {
				if (variant >= stage.variants) {
					line.addChild<sitka::Component>({.layout = {.padding = kStagePad, .flexGrow = 1.0F}}); // keeps the columns in line
					continue;
				}
				sitka::Ref<sitka::Rectangle> frame =
					line.addChild<sitka::Rectangle>({.layout = {.padding = kStagePad, .flexGrow = 1.0F}, .style = sitka::styles::inset});
				frame.addChild<AssetThumbnail>({
					.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
					.defName = defName,
					.traits = assets::TreeTraits{.ageClass = static_cast<uint8_t>(ageClass), .variant = variant},
					.coordinateSystem = coordinateSystem,
				});
			}
		}
	}

	// The asset's facts, its validation issues, and its source XML.
	void AssetDetailView::info(sitka::Ref<sitka::Component> column) {
		const assets::AssetDefinition&		   def = *assets::AssetRegistry::Get().getDefinition(defName);

		std::string meta;
		if (!def.label.empty()) {
			meta += def.label + "\n";
		}
		meta += "worldHeight  " + fmtFloat(def.worldHeight);
		for (const std::string& svgPath : def.svgPaths) {
			meta += "\nsvg  " + svgPath;
		}
		if (!def.scriptPath.empty()) {
			meta += "\nscript  " + def.scriptPath;
		}
		if (ground) {
			meta += "\nground  " + fmtFloat(def.ground.periodMeters) + " m at " + std::to_string(def.ground.pixelsPerMeter) + " px/m, " +
					std::to_string(def.variantCount) + " variants";
		}
		if (def.cultivation.has_value()) {
			meta += "\nstand  " + fmtFloat(def.cultivation->standWidthMeters) + " m wide";
		}
		if (!def.placement.groups.empty()) {
			std::string groups;
			for (size_t i = 0; i < def.placement.groups.size(); ++i) {
				groups += (i == 0 ? "" : ", ") + def.placement.groups[i];
			}
			meta += "\ngroups  " + groups;
		}
		column.addChild<sitka::Text>(
			{.layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = meta, .wrap = true, .overflowWrap = sitka::OverflowWrap::Anywhere}
		);
		issues(column);
		definitionWell(column, true);
	}

	// A garment's facts, its picture in each material, its validation issues, and its files as they are on disk: the XML, each slot's
	// drawings, and any script.
	void AssetDetailView::garmentInfo(sitka::Ref<sitka::Component> column) {
		const assets::AssetDefinition& def = *assets::AssetRegistry::Get().getDefinition(defName);
		const assets::GarmentDef&	   garment = *def.garment;
		const auto					   keyValue = [&column](const char* key, const std::string& value) {
			sitka::Ref<sitka::Component> line = column.addChild<sitka::Component>({.layout = row(kPaneKeyGap)});
			line.addChild<sitka::Text>({.size = {kPaneKeyWidth, sitka::kAuto}, .layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = key});
			line.addChild<sitka::Text>(
				{.layout = {.flexShrink = 1.0F}, .style = sitka::styles::text::body, .text = value, .wrap = true, .overflowWrap = sitka::OverflowWrap::Anywhere}
			);
		};
		if (!def.label.empty()) {
			keyValue("label", def.label);
		}
		keyValue("fits", garment.fits);
		std::string wornIn;
		for (const assets::ClothingSlot slot : garment.wornIn) {
			wornIn += (wornIn.empty() ? "" : ", ") + std::string(assets::kClothingSlotNames[static_cast<size_t>(slot)]);
		}
		if (garment.onBack) {
			wornIn += wornIn.empty() ? "the back" : ", the back";
		}
		keyValue("worn in", wornIn);
		std::string type;
		for (const std::string& branch : garment.type) {
			type += (type.empty() ? "" : " / ") + branch;
		}
		if (!type.empty()) {
			keyValue("type", type);
		}
		if (garment.armour) {
			keyValue("armour", "yes");
		}
		if (!garment.everyday) {
			keyValue("everyday", "no");
		}
		keyValue("made of", garment.materialGroup);
		garmentMaterials(column);
		issues(column);
		definitionWell(column, false);

		std::vector<std::filesystem::path> files;
		std::error_code					   unread;
		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(def.baseFolder, unread)) {
			if (entry.path().extension() == ".svg" || entry.path().extension() == ".lua") {
				files.push_back(entry.path());
			}
		}
		std::ranges::sort(files);
		for (const std::filesystem::path& file : files) {
			fileWell(column, file.extension() == ".svg" ? "Drawing" : "Script", file, false);
		}
	}

	// A garment's picture in every material it can be made of, on the colour of the panels a list is in.
	void AssetDetailView::garmentMaterials(sitka::Ref<sitka::Component> column) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&			 group = registry.getDefinition(defName)->garment->materialGroup;
		std::vector<std::string>	 materials = registry.getGroupMembers(group);
		std::erase_if(materials, [&](const std::string& name) { return !registry.getDefinition(name)->isMaterialOf(group); });
		std::ranges::sort(materials);
		column.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::label, .text = "IN A LIST"});
		sitka::Ref<sitka::Rectangle> panel = column.addChild<sitka::Rectangle>({
			.id = "am_garment_materials",
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .padding = kGap, .flexShrink = 0.0F},
			.style = {.backgroundColor = getContext()->getTheme().get(theme::tokens::theme::color::bgPanelRaised)},
		});
		for (const std::string& material : materials) {
			sitka::Ref<sitka::Component> line = panel.addChild<sitka::Component>({.layout = row(kPad)});
			for (const float side : {kListPicture, kLargePicture}) {
				line.addChild<AssetThumbnail>(
					{.size = {side, side}, .layout = {.flexShrink = 0.0F}, .defName = defName, .material = material, .coordinateSystem = coordinateSystem}
				);
			}
			line.addChild<sitka::Text>({.layout = {.flexShrink = 1.0F}, .style = sitka::styles::text::secondary, .text = material, .wrap = true});
		}
	}

	void AssetDetailView::issues(sitka::Ref<sitka::Component> column) {
		std::string warnings;
		bool		anyError = false;
		for (const auto& issue : assets::AssetRegistry::Get().getValidationReport().issues) {
			if (issue.defName != defName) {
				continue;
			}
			const bool isError = issue.severity == assets::Severity::Error;
			anyError = anyError || isError;
			warnings += (warnings.empty() ? "" : "\n") + std::string(isError ? "[error] " : "[warning] ");
			if (!issue.field.empty()) {
				warnings += issue.field + ": ";
			}
			warnings += issue.message;
		}
		if (!warnings.empty()) {
			const sitka::ColorToken tone = anyError ? theme::tokens::theme::color::statusCrit : theme::tokens::theme::color::statusWarn;
			column.addChild<sitka::Text>(
				{.layout = kKeepHeight,
				 .style = sitka::styles::text::body.extend({.color = getContext()->getTheme().get(tone)}),
				 .text = warnings,
				 .wrap = true,
				 .overflowWrap = sitka::OverflowWrap::Anywhere}
			);
		}
	}

	void AssetDetailView::definitionWell(sitka::Ref<sitka::Component> column, bool fill) {
		const assets::AssetDefinition& def = *assets::AssetRegistry::Get().getDefinition(defName);
		fileWell(column, "Definition", def.baseFolder / (def.baseFolder.filename().string() + ".xml"), fill);
	}

	// A file's text in a well that scrolls, filling the column's height, or at its full height in a column that
	// scrolls itself.
	void AssetDetailView::fileWell(sitka::Ref<sitka::Component> column, const std::string& kind, const std::filesystem::path& path, bool fill) {
		column.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::label, .text = toUpper(kind + "  -  " + path.filename().string())});
		sitka::Ref<sitka::Rectangle> well = column.addChild<sitka::Rectangle>({
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = kGap,
				 .flexGrow = fill ? 1.0F : 0.0F,
				 .flexShrink = fill ? 1.0F : 0.0F},
			.style = sitka::styles::inset,
			.overflow = sitka::Overflow::Scroll,
		});
		// Unwrapped, as the file reads, so the well scrolls sideways.
		well.addChild<sitka::Text>(
			{.layout = {.alignSelf = sitka::AlignItems::Start}, .style = sitka::styles::text::mono, .text = readFile(path)}
		);
	}

	// The item view at the pane's turn, its controls and overlay toggles above it, the sheet of turns below.
	void AssetDetailView::partsPreview(sitka::Ref<sitka::Component> column) {
		const assets::AssetDefinition&	def = *assets::AssetRegistry::Get().getDefinition(defName);
		const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
		const std::vector<uint32_t>		marked = pickedPlacements(*def.parts, pickedRow());

		sitka::Ref<sitka::Component> controls = column.addChild<sitka::Component>({.layout = row(kGap)});
		controls.addChild<sitka::Button>({
			.id = "am_turn_back",
			.label = std::format("-{}", kStepDegrees),
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { setPartsTurn((partsTurnQuanta + assets::kTurnQuantaPerTurn - kStepDegrees * kQuantaPerDegree) % assets::kTurnQuantaPerTurn); },
		});
		turnEntry = controls.addChild<sitka::TextInput>({
			.id = "am_turn",
			.size = {88.0F, sitka::kAuto},
			.text = degreesText(partsTurnQuanta),
			.selectAllOnFocus = true,
			.onSubmit =
				[this](const std::string& text) {
					// A number and nothing else; any size, wrapped into a turn before it becomes quanta.
					double			   degrees = 0.0;
					const char*		   end = text.data() + text.size();
					const auto		   parsed = std::from_chars(text.data(), end, degrees);
					const bool		   whole = parsed.ec == std::errc() && parsed.ptr == end && std::isfinite(degrees);
					setPartsTurn(whole ? assets::turnQuantaFromDegrees(std::fmod(degrees, 360.0)) : partsTurnQuanta);
					turnEntry.get()->selectAll();
				},
		});
		controls.addChild<sitka::Button>({
			.id = "am_turn_forward",
			.label = std::format("+{}", kStepDegrees),
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { setPartsTurn((partsTurnQuanta + kStepDegrees * kQuantaPerDegree) % assets::kTurnQuantaPerTurn); },
		});
		controls.addChild<sitka::Text>({.style = sitka::styles::text::secondary, .text = "degrees    click the view, then Left / Right turn it, Alt 1 degree"});

		// The detail level, the finest unless one is picked; the counts follow it, so a pick rebuilds the pane.
		std::vector<std::string> levels;
		for (const float density : def.detailLevels) {
			levels.push_back(std::format("{:g} px/m", density));
		}
		if (levels.size() > 1) {
			column.addChild<sitka::SegmentedControl>({
				.id = "am_level",
				.layout = kHug,
				.options = levels,
				.selected = partsPreviewLevel(def, partsLevel),
				.controlSize = sitka::ControlSize::Sm,
				.onChange =
					[this](int index) {
						partsLevel = static_cast<uint8_t>(index);
						pendingBuild = true;
						requestUpdate();
					},
			});
		}

		// The toggles are the legend: each overlay's swatch beside its name.
		sitka::Ref<sitka::Component> legend = column.addChild<sitka::Component>({.id = "am_overlays", .layout = row(16.0F)});
		const auto			   toggle = [&](const char* id, const char* label, const assets::StyleColor& color, bool PartsOverlays::*flag) {
			  sitka::Ref<sitka::Component> entry = legend.addChild<sitka::Component>({.layout = row(6.0F)});
			  entry.addChild<sitka::Rectangle>({.size = {12.0F, 12.0F}, .layout = kKeepHeight, .style = {.backgroundColor = worldview::colorOf(color)}});
			  entry.addChild<sitka::Checkbox>({
				  .id = id,
				  .label = label,
				  .checked = partsOverlays.*flag,
				  .onChange =
					  [this, flag](bool checked) {
						  partsOverlays.*flag = checked;
						  applyOverlays();
					  },
			  });
		};
		toggle("am_overlay_use", "Use areas", look.useAreaColor, &PartsOverlays::useAreas);
		toggle("am_overlay_clearance", "Clearance", look.clearanceColor, &PartsOverlays::clearance);
		toggle("am_overlay_footprints", "Footprints", look.footprintColor, &PartsOverlays::footprints);
		toggle("am_overlay_collider", "Collider", look.colliderColor, &PartsOverlays::collider);
		toggle("am_overlay_strips", "Depth strips", look.stripColor, &PartsOverlays::strips);

		// Focusable, so a click on it takes Left and Right; the arrows move focus as usual everywhere else.
		sitka::Ref<sitka::Rectangle> frame = column.addChild<sitka::Rectangle>({
			.id = "am_parts_large",
			.minSize = {sitka::kAuto, 0.0F},
			.layout = {.padding = 8.0F, .flexGrow = 3.0F},
			.style = sitka::styles::inset,
			.focusable = true,
			.onKeyDown =
				[this](sitka::KeyEvent& event) {
					if (event.consumed || event.type != sitka::KeyEvent::Type::Down ||
						(event.key != sitka::Key::Left && event.key != sitka::Key::Right)) {
						return;
					}
					const uint32_t step = (event.mods & sitka::ModAlt) != 0 ? kQuantaPerDegree : kStepDegrees * kQuantaPerDegree;
					const uint32_t forward = event.key == sitka::Key::Right ? step : assets::kTurnQuantaPerTurn - step;
					setPartsTurn((partsTurnQuanta + forward) % assets::kTurnQuantaPerTurn);
					event.consume();
				},
		});
		largePreview = frame.addChild<PartsPreview>({
			.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
			.defName = defName,
			.turnQuanta = partsTurnQuanta,
			.overlays = partsOverlays,
			.level = partsLevel,
			.marked = marked,
		});

		sitka::Ref<sitka::Component> sheet = column.addChild<sitka::Component>(
			{.id = "am_parts_sheet", .minSize = {sitka::kAuto, 0.0F}, .layout = flex(sitka::FlexDirection::Column, 6.0F, 2.0F)}
		);
		for (uint32_t sheetRow = 0; sheetRow < kSheetCount / kSheetColumns; ++sheetRow) {
			sitka::Ref<sitka::Component> cells =
				sheet.addChild<sitka::Component>({.minSize = {sitka::kAuto, 0.0F}, .layout = flex(sitka::FlexDirection::Row, 6.0F, 1.0F)});
			for (uint32_t cellIndex = 0; cellIndex < kSheetColumns; ++cellIndex) {
				const uint32_t quanta = (sheetRow * kSheetColumns + cellIndex) * kStepDegrees * kQuantaPerDegree;
				sitka::Ref<sitka::Rectangle> cell = cells.addChild<sitka::Rectangle>({
					.id = std::format("am_sheet_{}", quanta / kQuantaPerDegree),
					// A token width that the row's grow shares out evenly, whatever each label's width.
					.size = {1.0F, sitka::kAuto},
					.minSize = {0.0F, 0.0F},
					.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .padding = 4.0F, .flexGrow = 1.0F},
					.style = sitka::styles::inset,
					.pointerEvents = sitka::PointerEvents::Unit,
					.onClick = [this, quanta](sitka::PointerEvent&) { setPartsTurn(quanta); },
				});
				cell.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::label, .text = std::to_string(quanta / kQuantaPerDegree)});
				sheetPreviews.push_back(cell.addChild<PartsPreview>({
					.minSize = {0.0F, 0.0F},
					.layout = {.flexGrow = 1.0F},
					.defName = defName,
					.turnQuanta = quanta,
					.overlays = partsOverlays,
					.level = partsLevel,
					.kind = PartsPreview::Kind::SheetCell,
					.marked = marked,
				}));
			}
		}
	}

	// Counts, the parts list, the use areas and clearance with each shape's source, the drawings with their proportion
	// checks, and the validation issues by part.
	void AssetDetailView::partsInfo(sitka::Ref<sitka::Component> column) {
		const assets::AssetDefinition& def = *assets::AssetRegistry::Get().getDefinition(defName);
		const assets::PartsAsset&	   item = *def.parts;
		const sitka::Theme&			   palette = getContext()->getTheme();
		const auto toned = [&palette](sitka::ColorToken token) { return sitka::styles::text::body.extend({.color = palette.get(token)}); };
		const sitka::Style ok = toned(theme::tokens::theme::color::statusOk);
		const sitka::Style warn = toned(theme::tokens::theme::color::statusWarn);
		const sitka::Style crit = toned(theme::tokens::theme::color::statusCrit);

		const auto keyValue = [&column](const std::string& key, const std::string& value, const sitka::Style& valueStyle = sitka::styles::text::body) {
			sitka::Ref<sitka::Component> line = column.addChild<sitka::Component>({.layout = row(kPaneKeyGap)});
			line.addChild<sitka::Text>({
				.size = {kPaneKeyWidth, sitka::kAuto},
				.layout = kKeepHeight,
				.style = sitka::styles::text::secondary,
				.text = key,
				.wrap = true,
				.overflowWrap = sitka::OverflowWrap::Anywhere,
			});
			line.addChild<sitka::Text>(
				{.layout = {.flexShrink = 1.0F}, .style = valueStyle, .text = value, .wrap = true, .overflowWrap = sitka::OverflowWrap::Anywhere}
			);
		};
		const auto heading = [&column](const std::string& text) {
			column.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::label, .text = text});
		};

		if (!def.label.empty()) {
			keyValue("label", def.label);
		}
		size_t plainFaces = 0;
		for (const assets::PartDefinition& part : item.parts) {
			plainFaces += static_cast<size_t>(std::count_if(part.faces.begin(), part.faces.end(), [](const assets::PartFace& face) {
				return !face.drawing.has_value();
			}));
		}
		// Files, not uses: a drawing on both ends of a part is one drawing.
		std::set<std::string> tops;
		std::set<std::string> sides;
		std::set<std::string> areas;
		for (const assets::DrawingUseCheck& check : item.drawingChecks) {
			switch (check.kind) {
				case assets::DrawingUseCheck::Kind::Top:
					tops.insert(check.file);
					break;
				case assets::DrawingUseCheck::Kind::Face:
					sides.insert(check.file);
					break;
				case assets::DrawingUseCheck::Kind::Area:
					areas.insert(check.file);
					break;
			}
		}
		keyValue("parts", counted(item.parts.size(), "part") + ", " + counted(item.placements.size(), "placement"));
		keyValue("drawings", counted(tops.size(), "top") + ", " + counted(sides.size(), "side") + ", " + counted(areas.size(), "area"));
		keyValue("plain faces", std::to_string(plainFaces));
		const uint8_t level = partsPreviewLevel(def, partsLevel);
		const bool	  finest = level + 1U >= def.detailLevels.size();
		keyValue(
			"level",
			def.detailLevels.empty() ? "one level" : std::format("{:g} px/m{}", def.detailLevels[level], finest ? ", the finest" : "")
		);
		const assets::ItemView front = assets::buildItemMesh(def, 0, level, assets::GameViewConfig::Get().config());
		// A view refused for its size stopped counting just past the limit, so only that is known.
		keyValue(
			"vertices",
			front.refusal == assets::ViewRefusal::PastLimit ? std::format("over {} at that level, front on (turn 0): no view", assets::kMaxViewVertices)
			: front.error.empty()							 ? std::format("{} at that level, front on (turn 0)", front.vertexCount)
															 : std::string("no view at that level, front on (turn 0)")
		);

		// The def as its data model holds it. A press on a part or a placement there picks it, and a press on the picked
		// row clears the pick; the list and the previews show what the pane holds.
		heading("PARTS  -  METRES");
		partsList = column.addChild<PartsListView>({
			.id = "am_parts_list",
			.layout = kKeepHeight,
			.defName = defName,
			.picked = pickedRow(),
			.onPress =
				[this](assets::PartsListPick row) {
					const assets::AssetDefinition* shown = assets::AssetRegistry::Get().getDefinition(defName);
					if (shown == nullptr || shown->parts == nullptr) {
						return;
					}
					const bool again = pickedRow() == std::optional<assets::PartsListPick>(row);
					partsPick = again ? std::nullopt : assets::pickIdentity(assets::partsList(*shown->parts), row);
					applyMarked();
				},
		});

		// Each area and the shapes it was made of, so an artist sees which came from the XML and which from a drawing.
		heading("USE AREAS AND CLEARANCE  -  METRES");
		const auto areaRows = [&](const std::string& name, const assets::ItemArea& area) {
			std::string shapes;
			for (const assets::AuthoredAreaShape& shape : area.shapes) {
				shapes += (shapes.empty() ? "" : "\n") + shapeSource(shape) + (area.defaulted ? " (the default)" : "");
			}
			keyValue(name, shapes.empty() ? "none" : shapes);
		};
		for (const assets::ItemArea& area : item.useAreas) {
			areaRows(area.name.empty() ? "use area" : "use area " + area.name, area);
		}
		areaRows("clearance", item.clearance);

		// Every drawing use, so an artist sees which SVG is off and by how much.
		const float tolerance = assets::GameViewConfig::Get().config().aspectToleranceRelative;
		heading(std::format("DRAWINGS  -  PROPORTIONS WITHIN {:g}%", static_cast<double>(tolerance) * 100.0));
		if (item.drawingChecks.empty()) {
			column.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = "No drawings: every face and top is plain"});
		}
		for (const assets::DrawingUseCheck& check : item.drawingChecks) {
			sitka::Ref<sitka::Component> entry = column.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, 2.0F)});
			entry.addChild<sitka::Text>(
				{.layout = kKeepHeight, .style = sitka::styles::text::mono, .text = check.file, .wrap = true, .overflowWrap = sitka::OverflowWrap::Anywhere}
			);
			entry.addChild<sitka::Text>({
				.layout = kKeepHeight,
				.style = sitka::styles::text::secondary,
				.text = std::format("{}  -  {} m", check.covers, sizeText(check.coversMeters.x, check.coversMeters.y)),
				.wrap = true,
				.overflowWrap = sitka::OverflowWrap::Anywhere,
			});
			const auto ratios = [&check](const char* verdict) {
				return std::format(
					"{}  viewBox {:.3f}, covers {:.3f}, {:.1f}% off",
					verdict,
					static_cast<double>(check.viewBoxSize.x / check.viewBoxSize.y),
					static_cast<double>(check.coversMeters.x / check.coversMeters.y),
					static_cast<double>(check.aspectDifference) * 100.0
				);
			};
			std::string		 verdict;
			const sitka::Style* style = &crit;
			switch (check.verdict) {
				case assets::DrawingUseCheck::Verdict::Unread:
					verdict = "not read: see the validation issues";
					break;
				case assets::DrawingUseCheck::Verdict::Matches:
					verdict = ratios("ok");
					style = &ok;
					break;
				case assets::DrawingUseCheck::Verdict::Mismatch:
					verdict = ratios("off");
					break;
				case assets::DrawingUseCheck::Verdict::NoFill:
					verdict = "no filled shape, so no area: strokes are guides";
					break;
				case assets::DrawingUseCheck::Verdict::TooLarge:
					verdict = "refused by rule 13: " + check.limitProblem;
					break;
			}
			entry.addChild<sitka::Text>(
				{.layout = kKeepHeight, .style = *style, .text = verdict, .wrap = true, .overflowWrap = sitka::OverflowWrap::Anywhere}
			);
		}

		// Every issue of the def: under each part the loader named on it, the rest under the item.
		heading("VALIDATION");
		const auto issueList = [&](const std::string& title, const std::string& part) {
			std::string text;
			bool		anyError = false;
			for (const assets::ValidationIssue& issue : assets::AssetRegistry::Get().getValidationReport().issues) {
				const bool named = std::find(issue.parts.begin(), issue.parts.end(), part) != issue.parts.end();
				if (issue.defName != defName || (part.empty() ? !issue.parts.empty() : !named)) {
					continue;
				}
				anyError = anyError || issue.severity == assets::Severity::Error;
				text += (text.empty() ? "" : "\n") + std::string(issue.severity == assets::Severity::Error ? "[error] " : "[warning] ") + issue.message;
			}
			keyValue(title, text.empty() ? "no issues" : text, text.empty() ? ok : anyError ? crit : warn);
		};
		for (const assets::PartDefinition& part : item.parts) {
			issueList(part.name, part.name);
		}
		issueList("item", "");

		definitionWell(column, false);
	}

	void AssetDetailView::setPartsTurn(uint32_t turnQuanta) {
		partsTurnQuanta = turnQuanta % assets::kTurnQuantaPerTurn;
		if (PartsPreview* shown = largePreview.get()) {
			shown->setTurn(partsTurnQuanta);
		}
		if (sitka::TextInput* entry = turnEntry.get()) {
			entry->setText(degreesText(partsTurnQuanta));
		}
	}

	void AssetDetailView::applyOverlays() {
		if (PartsPreview* shown = largePreview.get()) {
			shown->setOverlays(partsOverlays);
		}
		for (const sitka::Ref<PartsPreview>& cell : sheetPreviews) {
			if (PartsPreview* shown = cell.get()) {
				shown->setOverlays(partsOverlays);
			}
		}
	}

	std::optional<assets::PartsListPick> AssetDetailView::pickedRow() const {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (!partsPick.has_value() || def == nullptr || def->parts == nullptr) {
			return std::nullopt;
		}
		return assets::resolvePick(assets::partsList(*def->parts), *partsPick);
	}

	void AssetDetailView::applyMarked() {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (def == nullptr || def->parts == nullptr) {
			return;
		}
		const std::optional<assets::PartsListPick> row = pickedRow();
		if (PartsListView* list = partsList.get()) {
			list->showPicked(row);
		}
		const std::vector<uint32_t> marked = pickedPlacements(*def->parts, row);
		if (PartsPreview* shown = largePreview.get()) {
			shown->setMarked(marked);
		}
		for (const sitka::Ref<PartsPreview>& cell : sheetPreviews) {
			if (PartsPreview* shown = cell.get()) {
				shown->setMarked(marked);
			}
		}
	}

	void AssetDetailView::update(float /*dt*/) {
		if (pendingBuild) {
			pendingBuild = false;
			build();
		}
	}

	void AssetDetailView::applyVariantSeeds() {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		const std::string			   mark = def != nullptr && def->drawsMark(markPick) ? markPick : std::string();
		for (int i = 0; i < kVariants; ++i) {
			if (AssetThumbnail* thumb = variants[static_cast<std::size_t>(i)].get()) {
				thumb->setAsset(defName, procedural || ground ? variantBase + static_cast<uint32_t>(i) : 42U);
				thumb->setMark(mark);
			}
		}
		if (AssetThumbnail* thumb = tiling.get()) {
			thumb->setAsset(defName, variantBase);
		}
	}

	void AssetDetailView::randomize() {
		variantBase += static_cast<uint32_t>(kVariants); // step to the next block of seeds
		applyVariantSeeds();
	}

} // namespace asset_manager
