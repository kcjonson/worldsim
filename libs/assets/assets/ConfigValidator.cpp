// Config Validator Implementation
// Validates the construction, priority, mood, and memory configuration.

#include "assets/ConfigValidator.h"
#include "assets/AssetRegistry.h"
#include "assets/ConstructionRegistry.h"
#include "assets/MemoryConfig.h"
#include "assets/MoodConfig.h"
#include "assets/PriorityConfig.h"
#include "assets/TerrainConfig.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace assets {

std::vector<ValidationError> ConfigValidator::errors;

bool ConfigValidator::validatePriorityConfig() {
    const auto& priorityConfig = PriorityConfig::Get();

    bool valid = true;

    for (const std::string& problem : priorityConfig.problems()) {
        addError("PriorityConfig", problem);
        valid = false;
    }

    const float scale = priorityConfig.getDistanceFactorConfig().scale;
    if (std::isfinite(scale) && scale <= 0.0F) {
        addError("PriorityConfig", "DistanceFactor scale must be a positive number", "got " + std::to_string(scale));
        valid = false;
    }

    return valid;
}

bool ConfigValidator::validateMemory(const MemoryConfig& config) {
    const std::string source = "Memory";

    if (!config.loaded()) {
        addError(source, "No memory config loaded", "Ensure assets/world/creatures/Human/memory.xml exists and is valid");
        return false;
    }

    if (!std::isfinite(config.recentSightingGameMinutes()) || config.recentSightingGameMinutes() <= 0.0F) {
        addError(source, "RecentSighting gameMinutes must be a positive number", "Set <RecentSighting gameMinutes=\"...\"/>");
        return false;
    }
    if (!std::isfinite(config.inSightGameMinutes()) || config.inSightGameMinutes() <= 0.0F ||
        config.inSightGameMinutes() > config.recentSightingGameMinutes()) {
        addError(
            source, "InSight gameMinutes must be a positive number no longer than RecentSighting", "Set <InSight gameMinutes=\"...\"/>"
        );
        return false;
    }
    return true;
}

bool ConfigValidator::validateTerrain(const TerrainConfig& config) {
    const float wading = config.wadingSpeedModifier();
    if (!std::isfinite(wading) || wading <= 0.0F) {
        addError("Terrain", "wadingSpeedModifier must be positive, got " + std::to_string(wading),
                 "Set <wadingSpeedModifier> to a positive value (1.0 = no change)");
        return false;
    }
    return true;
}

bool ConfigValidator::validateMood(const MoodConfig& config) {
    const std::string source = "Mood";
    bool valid = true;

    for (const std::string& problem : config.problems()) {
        addError(source, problem);
        valid = false;
    }

    if (!config.loaded()) {
        if (config.problems().empty()) {
            addError(source, "No mood config loaded", "Ensure assets/world/creatures/Human/mood.xml exists and is valid");
        }
        return false;
    }

    if (std::isfinite(config.pointsPerGameHour()) && config.pointsPerGameHour() <= 0.0F) {
        addError(source, "Easing pointsPerGameHour must be a positive number", "Set <Easing pointsPerGameHour=\"...\"/>");
        valid = false;
    }

    const NeedPenaltyCurve& curve = config.needPenaltyCurve();
    if (std::isfinite(curve.comfortable) && std::isfinite(curve.warning) && std::isfinite(curve.penaltyAtWarning)) {
        if (curve.warning <= 0.0F || curve.comfortable <= curve.warning || curve.comfortable > 100.0F) {
            addError(source, "NeedPenalty needs 0 < warning < comfortable <= 100",
                     "comfortable " + std::to_string(curve.comfortable) + ", warning " + std::to_string(curve.warning));
            valid = false;
        }
        if (curve.penaltyAtWarning < 0.0F || curve.penaltyAtWarning > 1.0F) {
            addError(source, "NeedPenalty penaltyAtWarning must be 0 to 1",
                     "got " + std::to_string(curve.penaltyAtWarning));
            valid = false;
        }
    }

    const auto& bands = config.bands();
    if (bands.empty()) {
        addError(source, "No mood bands", "Add <Band name=\"...\" from=\"...\"/> entries inside <Bands>");
        return false;
    }
    for (size_t i = 0; i < bands.size(); ++i) {
        if (bands[i].name.empty()) {
            addError(source, "A <Band> has no name");
            valid = false;
        }
        if (std::isfinite(bands[i].from) && i > 0 && bands[i].from == bands[i - 1].from) {
            addError(source, "Bands '" + bands[i - 1].name + "' and '" + bands[i].name + "' start at the same mood");
            valid = false;
        }
    }
    if (std::isfinite(bands.back().from) && bands.back().from > 0.0F) {
        addError(source, "The lowest band must start at 0 or below so every mood has a band",
                 "Band '" + bands.back().name + "' starts at " + std::to_string(bands.back().from));
        valid = false;
    }

    return valid;
}

bool ConfigValidator::validateConstruction() {
    const auto& reg = ConstructionRegistry::Get();

    bool valid = true;

    // Materials must be loaded and each palette must be non-empty.
    if (!reg.materialsLoaded()) {
        addError("ConstructionMaterials",
                 "No construction materials loaded",
                 "Ensure assets/config/construction/materials.xml exists and is valid");
        return false;
    }

    // Each material's pattern blocks: what kept them out when they were read.
    for (const ConfigParseError& problem : reg.patternProblems()) {
        addError("ConstructionMaterials", problem.message, problem.context);
        valid = false;
    }

    for (const auto& [name, mat] : reg.getAllMaterials()) {
        // Numeric rates must be positive: a zero workRate yields workTotal 0 (a
        // free instant building) and a zero costRate yields no material
        // requirement at all. beauty is intentionally unchecked (may be 0 or
        // negative). See ConstructionRegistry.test.cpp
        // Validation_RejectsMaterialsAndOpeningsOutOfRange for the contract this enforces.
        if (mat.costRatePerSquareMeter <= 0.0F) {
            addError("ConstructionMaterials",
                     "Material '" + name + "' costRatePerSquareMeter must be positive, got " +
                         std::to_string(mat.costRatePerSquareMeter),
                     "Set <costRatePerSquareMeter> to a positive value");
            valid = false;
        }
        if (mat.workRatePerSquareMeter <= 0.0F) {
            addError("ConstructionMaterials",
                     "Material '" + name + "' workRatePerSquareMeter must be positive, got " +
                         std::to_string(mat.workRatePerSquareMeter),
                     "Set <workRatePerSquareMeter> to a positive value");
            valid = false;
        }
        if (mat.hp <= 0.0F) {
            addError("ConstructionMaterials",
                     "Material '" + name + "' hp must be positive, got " + std::to_string(mat.hp),
                     "Set <hp> to a positive value");
            valid = false;
        }
        if (mat.speedModifier <= 0.0F) {
            addError("ConstructionMaterials",
                     "Material '" + name + "' speedModifier must be positive, got " +
                         std::to_string(mat.speedModifier),
                     "Set <speedModifier> to a positive value (1.0 = no change)");
            valid = false;
        }
        if (mat.flammability < 0.0F || mat.flammability > 1.0F) {
            addError("ConstructionMaterials",
                     "Material '" + name + "' flammability must be in [0, 1], got " +
                         std::to_string(mat.flammability),
                     "0.0 = fireproof, 1.0 = highly flammable");
            valid = false;
        }

        // A site records deliveries as totals, which would lose which one an item that is its own thing was.
        if (const AssetDefinition* item = AssetRegistry::Get().getDefinition(name); item != nullptr && item->isUniqueItem()) {
            addError("ConstructionMaterials",
                     "Material '" + name + "' is an item with stackSize 1, which a site can't count",
                     "Give the item a <stackSize> over 1");
            valid = false;
        }

        // Wall thickness preset validation
        std::unordered_map<std::string, bool> seenPresetNames;
        for (const auto& preset : mat.wallThicknesses) {
            if (seenPresetNames.count(preset.name)) {
                addError("ConstructionMaterials",
                         "Material '" + name + "' has duplicate wall preset name '" + preset.name + "'",
                         "Each preset name must be unique within a material");
                valid = false;
            }
            seenPresetNames[preset.name] = true;

            if (preset.thicknessMeters <= 0.0F) {
                addError("ConstructionMaterials",
                         "Material '" + name + "' preset '" + preset.name +
                             "' thicknessMeters must be positive, got " +
                             std::to_string(preset.thicknessMeters),
                         "Set <thicknessMeters> to a positive value");
                valid = false;
            }
            if (preset.costMultiplier <= 0.0F) {
                addError("ConstructionMaterials",
                         "Material '" + name + "' preset '" + preset.name +
                             "' costMultiplier must be positive, got " +
                             std::to_string(preset.costMultiplier),
                         "Set <costMultiplier> to a positive value");
                valid = false;
            }
            if (preset.workMultiplier <= 0.0F) {
                addError("ConstructionMaterials",
                         "Material '" + name + "' preset '" + preset.name +
                             "' workMultiplier must be positive, got " +
                             std::to_string(preset.workMultiplier),
                         "Set <workMultiplier> to a positive value");
                valid = false;
            }
            if (preset.hpMultiplier <= 0.0F) {
                addError("ConstructionMaterials",
                         "Material '" + name + "' preset '" + preset.name +
                             "' hpMultiplier must be positive, got " +
                             std::to_string(preset.hpMultiplier),
                         "Set <hpMultiplier> to a positive value");
                valid = false;
            }
            if (preset.insulation < 0.0F) {
                addError("ConstructionMaterials",
                         "Material '" + name + "' preset '" + preset.name +
                             "' insulation must be >= 0, got " + std::to_string(preset.insulation),
                         "Set <insulation> to a non-negative value");
                valid = false;
            }
        }
    }

    // Constraints must be loaded and internally consistent.
    if (!reg.constraintsLoaded()) {
        addError("ConstructionConstraints",
                 "Construction constraints not loaded",
                 "Ensure assets/config/construction/constraints.xml exists and is valid");
        return false;
    }

    const auto& c = reg.constraints();

    if (c.minCornerAngleDegrees <= 0.0F || c.minCornerAngleDegrees >= 180.0F) {
        addError("ConstructionConstraints",
                 "minCornerAngleDegrees must be in (0, 180), got " +
                     std::to_string(c.minCornerAngleDegrees),
                 "Suggested range: 15-60 degrees");
        valid = false;
    }

    if (c.pathingClearanceMeters > c.segmentClearanceMeters) {
        addError("ConstructionConstraints",
                 "pathingClearanceMeters (" + std::to_string(c.pathingClearanceMeters) +
                     ") must be <= segmentClearanceMeters (" +
                     std::to_string(c.segmentClearanceMeters) + ")",
                 "segmentClearance enforces the gap that pathingClearance requires");
        valid = false;
    }

    if (c.minAreaSquareMeters >= c.maxAreaSquareMeters) {
        addError("ConstructionConstraints",
                 "minAreaSquareMeters must be < maxAreaSquareMeters",
                 "Got min=" + std::to_string(c.minAreaSquareMeters) +
                     " max=" + std::to_string(c.maxAreaSquareMeters));
        valid = false;
    }

    if (c.maxPoints < 3) {
        addError("ConstructionConstraints",
                 "maxPoints must be >= 3 (a triangle is the minimum polygon), got " +
                     std::to_string(c.maxPoints),
                 "");
        valid = false;
    }

    if (c.refundPercent < 0.0F || c.refundPercent > 100.0F) {
        addError("ConstructionConstraints",
                 "refundPercent must be in [0, 100], got " + std::to_string(c.refundPercent),
                 "");
        valid = false;
    }

    if (c.builderSpotMinSpacingMeters <= 0.0F) {
        addError("ConstructionConstraints",
                 "builderSpotMinSpacingMeters must be positive, got " +
                     std::to_string(c.builderSpotMinSpacingMeters),
                 "Set <builderSpotMinSpacingMeters> to a positive value (suggested: 1.0)");
        valid = false;
    }

    // Wall constraint validation
    if (c.minSegmentLengthMeters <= 0.0F) {
        addError("ConstructionConstraints",
                 "minSegmentLengthMeters must be positive, got " +
                     std::to_string(c.minSegmentLengthMeters),
                 "Set <minSegmentLengthMeters> to a positive value (suggested: 0.5)");
        valid = false;
    }

    if (c.minWallJunctionAngleDegrees <= 0.0F || c.minWallJunctionAngleDegrees >= 180.0F) {
        addError("ConstructionConstraints",
                 "minWallJunctionAngleDegrees must be in (0, 180), got " +
                     std::to_string(c.minWallJunctionAngleDegrees),
                 "Suggested range: 15-60 degrees");
        valid = false;
    }

    if (c.minParallelClearanceMeters < 0.0F) {
        addError("ConstructionConstraints",
                 "minParallelClearanceMeters must be >= 0, got " +
                     std::to_string(c.minParallelClearanceMeters),
                 "Set <minParallelClearanceMeters> to a non-negative value");
        valid = false;
    }

    if (c.minParallelClearanceMeters > 0.0F && c.minParallelClearanceMeters < c.pathingClearanceMeters) {
        addError("ConstructionConstraints",
                 "minParallelClearanceMeters (" + std::to_string(c.minParallelClearanceMeters) +
                     ") must be >= pathingClearanceMeters (" +
                     std::to_string(c.pathingClearanceMeters) + ") so colonists can pass between walls",
                 "Increase <minParallelClearanceMeters> or decrease <pathingClearanceMeters>");
        valid = false;
    }

    if (!(c.wallHeightMeters > 0.0F && c.wallHeightMeters <= 10.0F)) {
        addError("ConstructionConstraints",
                 "wallHeightMeters must be above 0 and at most 10, got " + std::to_string(c.wallHeightMeters),
                 "Set <wallHeightMeters> to a wall's height in metres (suggested: 2.5)");
        valid = false;
    }

    if (!(c.foundationHeightMeters > 0.0F && c.foundationHeightMeters <= 0.3F)) {
        addError("ConstructionConstraints",
                 "foundationHeightMeters must be above 0 and at most 0.3, got " + std::to_string(c.foundationHeightMeters),
                 "Set <foundationHeightMeters> to a foundation's step in metres (suggested: 0.15)");
        valid = false;
    }

    if (!(c.floorDirectionToleranceMeters >= 0.0F && c.floorDirectionToleranceMeters <= 1.0F)) {
        addError("ConstructionConstraints",
                 "floorDirectionToleranceMeters must be from 0 to 1, got " + std::to_string(c.floorDirectionToleranceMeters),
                 "Set <floorDirectionToleranceMeters> to how close two straight runs' lengths count as tied (suggested: 0.25)");
        valid = false;
    }

    if (!(c.floorDirectionMinimumRunMeters >= 0.0F && c.floorDirectionMinimumRunMeters <= 10.0F)) {
        addError("ConstructionConstraints",
                 "floorDirectionMinimumRunMeters must be from 0 to 10, got " + std::to_string(c.floorDirectionMinimumRunMeters),
                 "Set <floorDirectionMinimumRunMeters> to the shortest straight run that sets a floor's direction (suggested: 1.8)");
        valid = false;
    }

    if (c.openingMarginMeters < 0.0F) {
        addError("ConstructionConstraints",
                 "openingMarginMeters must be >= 0, got " + std::to_string(c.openingMarginMeters),
                 "Set <openingMarginMeters> to a non-negative value (suggested: 0.3)");
        valid = false;
    }

    if (!(c.openAheadMeters >= 0.0F && c.openAheadMeters <= 5.0F)) {
        addError("ConstructionConstraints",
                 "openAheadMeters must be from 0 to 5, got " + std::to_string(c.openAheadMeters),
                 "Set <openAheadMeters> to how near a walker comes before a door opens for him (suggested: 0.5)");
        valid = false;
    }

    if (!(c.holdOpenSeconds >= 0.0F && c.holdOpenSeconds <= 60.0F)) {
        addError("ConstructionConstraints",
                 "holdOpenSeconds must be from 0 to 60, got " + std::to_string(c.holdOpenSeconds),
                 "Set <holdOpenSeconds> to how long a door stays open after it was last needed (suggested: 1.0)");
        valid = false;
    }

    // Opening type validation. Cost/work are constants per type; widths must be
    // positive, the material must resolve, pathable is a parsed bool (no check
    // needed), and the opening plus its end margins must fit within the LONGEST
    // wall a tool could draw, or it could never be placed anywhere. Cross-checks
    // materials AND constraints, so it runs here after both are confirmed loaded.
    for (const auto& type : reg.openingTypes()) {
        if (type.widthMeters <= 0.0F) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' widthMeters must be positive, got " +
                         std::to_string(type.widthMeters),
                     "Set <widthMeters> to a positive value");
            valid = false;
        }
        if (type.material.empty() || reg.getMaterial(type.material) == nullptr) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' references unknown material '" + type.material + "'",
                     "Set <material> to a loaded construction material (e.g. Wood)");
            valid = false;
        }
        if (type.costItems <= 0.0F) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' costItems must be positive, got " +
                         std::to_string(type.costItems),
                     "Set <costItems> to a positive value");
            valid = false;
        }
        if (type.workUnits <= 0.0F) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' workUnits must be positive, got " +
                         std::to_string(type.workUnits),
                     "Set <workUnits> to a positive value");
            valid = false;
        }
        if (type.sillMeters < 0.0F) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' sillMeters must be 0 or more, got " +
                         std::to_string(type.sillMeters) + " m",
                     "Set <sillMeters> to the height the opening starts at (a door's is 0)");
            valid = false;
        }
        if (!(type.headMeters > type.sillMeters)) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' headMeters must be above its sillMeters (" +
                         std::to_string(type.sillMeters) + " m), got " + std::to_string(type.headMeters) + " m",
                     "Set <headMeters> to the height the opening ends at (suggested: 2.0)");
            valid = false;
        } else if (type.headMeters > c.wallHeightMeters) {
            addError("ConstructionOpenings",
                     "Opening type '" + type.name + "' headMeters must be at most wallHeightMeters (" +
                         std::to_string(c.wallHeightMeters) + " m), got " + std::to_string(type.headMeters) + " m",
                     "Lower <headMeters> or raise <wallHeightMeters> in constraints.xml");
            valid = false;
        }
        // Fit sanity: an opening needs width + 2*margin of wall to honor its end
        // margins. Reject a type only if that exceeds the LONGEST wall a tool could
        // draw -- a wall can't be longer than the largest foundation's diagonal, so
        // bound it coarsely by the DIAGONAL of the max-area square, sqrt(2*maxArea)
        // (the side, sqrt(maxArea), would under-count and false-reject a type that
        // fits on a diagonal wall). A type needing more than that could never be
        // placed on any legal wall.
        if (type.widthMeters > 0.0F && c.maxAreaSquareMeters > 0.0F) {
            const float needed = type.widthMeters + 2.0F * c.openingMarginMeters;
            const float maxWallLength = std::sqrt(2.0F * c.maxAreaSquareMeters);
            if (needed > maxWallLength) {
                addError("ConstructionOpenings",
                         "Opening type '" + type.name + "' needs " + std::to_string(needed) +
                             " m (width + 2*margin) but the longest possible wall is about " +
                             std::to_string(maxWallLength) + " m",
                         "Reduce <widthMeters>/<openingMarginMeters> or raise <maxAreaSquareMeters>");
                valid = false;
            }
        }
    }

    // Opening thickness presets: one or more where there is an opening type to place, names unique
    // and none a wall preset's (one strip shows either set), each above 0 and at most the thickest
    // wall preset (a thicker one fits no wall), ascending; defaultThickness names one of them.
    const auto& openingThicknesses = reg.openingThicknesses();
    if (openingThicknesses.empty() && !reg.openingTypes().empty()) {
        addError("ConstructionOpenings",
                 "Opening has no <Thickness> preset; doors and windows need one or more",
                 "Add <Thickness name=\"Regular\"><thicknessMeters>0.08</thicknessMeters></Thickness> under <Opening>");
        valid = false;
    }
    const ThicknessPreset* thickestWall = nullptr;
    for (const auto& [name, mat] : reg.getAllMaterials()) {
        for (const auto& preset : mat.wallThicknesses) {
            if (thickestWall == nullptr || preset.thicknessMm > thickestWall->thicknessMm) {
                thickestWall = &preset;
            }
        }
    }
    for (size_t index = 0; index < openingThicknesses.size(); ++index) {
        const OpeningThickness& thickness = openingThicknesses[index];
        for (size_t earlier = 0; earlier < index; ++earlier) {
            if (openingThicknesses[earlier].name == thickness.name) {
                addError("ConstructionOpenings",
                         "Opening <Thickness name> '" + thickness.name + "' is used more than once",
                         "Each opening thickness preset needs its own name");
                valid = false;
                break;
            }
        }
        for (const auto& [materialName, mat] : reg.getAllMaterials()) {
            if (reg.getThicknessPreset(materialName, thickness.name) != nullptr) {
                addError("ConstructionOpenings",
                         "Opening <Thickness name> '" + thickness.name + "' is also a wall preset of material '" +
                             materialName + "'",
                         "Opening thickness presets and wall presets must not share a name");
                valid = false;
            }
        }
        const int64_t thickestWallMm = thickestWall != nullptr ? thickestWall->thicknessMm : 0;
        if (thickness.thicknessMm <= 0 || thickness.thicknessMm > thickestWallMm) {
            addError("ConstructionOpenings",
                     "Opening thickness '" + thickness.name +
                         "' thicknessMeters must be above 0 and at most the thickest wall preset (" +
                         std::to_string(thickestWall != nullptr ? thickestWall->thicknessMeters : 0.0F) + " m), got " +
                         std::to_string(thickness.thicknessMeters) + " m",
                     "An opening is never thicker than its wall");
            valid = false;
        }
        if (index > 0 && thickness.thicknessMm <= openingThicknesses[index - 1].thicknessMm) {
            addError("ConstructionOpenings",
                     "Opening thickness '" + thickness.name + "' thicknessMeters must be above the preset before it ('" +
                         openingThicknesses[index - 1].name + "', " +
                         std::to_string(openingThicknesses[index - 1].thicknessMeters) + "), got " +
                         std::to_string(thickness.thicknessMeters),
                     "List the <Thickness> presets thinnest first");
            valid = false;
        }
    }
    if ((!openingThicknesses.empty() || !reg.defaultOpeningThickness().empty()) &&
        reg.getOpeningThickness(reg.defaultOpeningThickness()) == nullptr) {
        addError("ConstructionOpenings",
                 "Opening defaultThickness '" + reg.defaultOpeningThickness() + "' names no <Thickness> preset",
                 "Set <Opening defaultThickness> to the name of one of its <Thickness> presets");
        valid = false;
    }

    // Snapping must be loaded with positive radii.
    if (!reg.snappingLoaded()) {
        addError("ConstructionSnapping",
                 "Construction snapping config not loaded",
                 "Ensure assets/config/construction/snapping.xml exists and is valid");
        return false;
    }

    const auto& s = reg.snapping();

    const char* const snappingSource = "ConstructionSnapping";

    const auto require = [&](const char* source, bool ok, const char* name, float value, const char* bound) {
        if (!ok) {
            addError(source, std::string(name) + " must be " + bound + ", got " + std::to_string(value), "");
            valid = false;
        }
    };
    for (const ConfigParseError& problem : reg.renderingProblems()) {
        addError("ConstructionRendering", problem.message, problem.context);
        valid = false;
    }

    const float angleWindow = s.effectiveGuideAngleWindowDegrees();
    const float crossingMinimum = s.effectiveGuideCrossingMinAngleDegrees();

    require(snappingSource, s.angleIncrementDegrees > 0.0F && s.angleIncrementDegrees <= 90.0F, "angleIncrementDegrees",
            s.angleIncrementDegrees, "in (0, 90]");
    require(snappingSource, s.vertexSnapRadiusPx > 0.0F, "vertexSnapRadiusPx", s.vertexSnapRadiusPx, "positive");
    require(snappingSource, s.edgeSnapRadiusPx > 0.0F, "edgeSnapRadiusPx", s.edgeSnapRadiusPx, "positive");
    require(snappingSource, s.originCloseRadiusPx > 0.0F, "originCloseRadiusPx", s.originCloseRadiusPx, "positive");
    require(snappingSource, s.guideRangeMeters > 0.0F, "guideRangeMeters", s.guideRangeMeters, "positive");
    require(snappingSource, s.itemAlignRangeMeters >= 0.0F, "itemAlignRangeMeters", s.itemAlignRangeMeters, "non-negative");
    require(snappingSource, s.guideTolerancePx > 0.0F, "guideTolerancePx", s.guideTolerancePx, "positive");
    require(snappingSource, angleWindow >= 0.0F && angleWindow < 90.0F, "the angle catch window", angleWindow, "in [0, 90)");
    require(snappingSource, crossingMinimum > s.guideDirectionToleranceDegrees && crossingMinimum <= 90.0F,
            "the crossing minimum angle", crossingMinimum, "above the direction tolerance and at most 90");
    require(snappingSource, s.guideCrossingRadiusPx >= s.guideTolerancePx, "guideCrossingRadiusPx", s.guideCrossingRadiusPx,
            "at least guideTolerancePx");
    require(snappingSource, s.guideDirectionToleranceDegrees > 0.0F && s.guideDirectionToleranceDegrees < angleWindow,
            "guideDirectionToleranceDegrees", s.guideDirectionToleranceDegrees,
            "positive and below the angle catch window");
    require(snappingSource, s.nearbyGuideDirectionLimit >= 0, "nearbyGuideDirectionLimit",
            static_cast<float>(s.nearbyGuideDirectionLimit), "non-negative");
    require(snappingSource, s.guideCornerLimit >= 0, "guideCornerLimit", static_cast<float>(s.guideCornerLimit), "non-negative");

    require(snappingSource, s.commonLengthRangeMeters >= 0.0F, "commonLengthRangeMeters", s.commonLengthRangeMeters, "non-negative");
    require(snappingSource, s.commonLengthCatchPx >= 0.0F, "commonLengthCatchPx", s.commonLengthCatchPx, "non-negative");
    require(snappingSource, s.commonLengthMergeMeters >= 0.0F && s.commonLengthMergeMeters < s.commonLengthMinimumMeters,
            "commonLengthMergeMeters", s.commonLengthMergeMeters, "non-negative and below commonLengthMinimumMeters");
    const std::string maxCountBound =
        "in [0, " + std::to_string(kMaxCommonLengthCount) + "] (the most common lengths the snap engine reports)";
    require(snappingSource, s.commonLengthMaxCount >= 0 && s.commonLengthMaxCount <= kMaxCommonLengthCount, "commonLengthMaxCount",
            static_cast<float>(s.commonLengthMaxCount), maxCountBound.c_str());
    require(snappingSource, s.commonLengthMinimumMeters >= 0.0F, "commonLengthMinimumMeters", s.commonLengthMinimumMeters,
            "non-negative");
    // The rounding bands: at least one, the first from 0 px per metre, each starting above the one before
    // with a finer increment from the allowed set, and the last, the closest zooms', at the finest, 0.1 m.
    {
        constexpr std::array<float, 7> kAllowedIncrements{0.1F, 0.2F, 0.5F, 1.0F, 2.0F, 5.0F, 10.0F};
        const auto allowed = [&](float increment) {
            return std::find(kAllowedIncrements.begin(), kAllowedIncrements.end(), increment) != kAllowedIncrements.end();
        };
        const std::size_t count = s.lengthIncrementBandCount;
        bool              bandsValid = count > 0 && s.lengthIncrementBands[0].fromPixelsPerMeter == 0.0F &&
                          s.lengthIncrementBands[count - 1].incrementMeters == kAllowedIncrements.front();
        for (std::size_t index = 0; bandsValid && index < count; ++index) {
            const LengthIncrementBand& band = s.lengthIncrementBands[index];
            bandsValid = allowed(band.incrementMeters) &&
                         (index == 0 || (band.fromPixelsPerMeter > s.lengthIncrementBands[index - 1].fromPixelsPerMeter &&
                                         band.incrementMeters < s.lengthIncrementBands[index - 1].incrementMeters));
        }
        if (!bandsValid) {
            addError(snappingSource,
                     "lengthIncrementBands must start from 0 px per metre, rise in fromPixelsPerMeter with each band finer than "
                     "the last, use increments of 0.1, 0.2, 0.5, 1, 2, 5 or 10 m, and end on 0.1 m",
                     "");
            valid = false;
        }
    }
    require(snappingSource, s.doubleClickSeconds > 0.0F, "doubleClickSeconds", s.doubleClickSeconds, "positive");
    require(snappingSource, s.doubleClickDistancePx >= 0.0F, "doubleClickDistancePx", s.doubleClickDistancePx, "non-negative");
	const BrushConfig& brush = s.brush;
	require(snappingSource, brush.minimumWidthMeters >= 0.1F, "minimumWidthMeters", brush.minimumWidthMeters, "at least 0.1");
	require(
		snappingSource,
		brush.maximumWidthMeters >= brush.minimumWidthMeters && brush.maximumWidthMeters <= 100.0F,
		"maximumWidthMeters",
		brush.maximumWidthMeters,
		"from minimumWidthMeters to 100"
	);
	require(snappingSource, brush.stepFraction > 0.0F && brush.stepFraction < 1.0F, "stepFraction", brush.stepFraction, "between 0 and 1");
	require(
		snappingSource,
		brush.widthRoundingMeters >= 0.01F && brush.widthRoundingMeters <= brush.minimumWidthMeters,
		"widthRoundingMeters",
		brush.widthRoundingMeters,
		"from 0.01 to minimumWidthMeters"
	);
	require(snappingSource, brush.previousOutlineSeconds >= 0.0F, "previousOutlineSeconds", brush.previousOutlineSeconds, "non-negative");
	if (brush.smallerKey == brush.largerKey) {
		addError(snappingSource, "smallerKey and largerKey must be two characters", "");
		valid = false;
	}
	const float brushWidth = s.drawingSettingsDefaults.brushWidthMeters;
	require(
		snappingSource,
		brushWidth >= brush.minimumWidthMeters && brushWidth <= brush.maximumWidthMeters,
		"brushWidthMeters",
		brushWidth,
		"from minimumWidthMeters to maximumWidthMeters"
	);

	return valid;
}

std::vector<ValidationError> ConfigValidator::validatePatterns(const PatternsRead& patterns) {
    std::vector<ValidationError> found;
    const char* const source = "ConstructionMaterials";
    const auto refuse = [&](const std::string& message) { found.push_back({source, message, ""}); };
    const auto require = [&](bool ok, const std::string& label, const char* key, float value, const char* bound) {
        if (!ok) {
            refuse(label + " " + key + " must be " + bound + ", got " + std::to_string(value));
        }
    };
    const auto checkPattern = [&](const std::string& label, const PatternDef& pattern) {
        if (!pattern.floorboards.has_value()) {
            return;
        }
        const FloorboardsLook& boards = *pattern.floorboards;
        const float width = boards.boardWidthMeters;
        const float stagger = boards.rowStaggerFraction;
        const float jitter = boards.rowJitterFraction;
        require(width >= 0.05F && width <= 1.0F, label, "boardWidthMeters", width, "from 0.05 to 1");
        require(boards.boardLengthMeters >= 2.0F * width && boards.boardLengthMeters <= 10.0F, label, "boardLengthMeters",
                boards.boardLengthMeters, "at least twice boardWidthMeters and at most 10");
        require(boards.jointWidthMeters > 0.0F && boards.jointWidthMeters <= 0.25F * width, label, "jointWidthMeters",
                boards.jointWidthMeters, "above 0 and at most a quarter of boardWidthMeters");
        require(stagger >= 0.2F && stagger <= 0.8F, label, "rowStaggerFraction", stagger, "from 0.2 to 0.8");
        require(jitter >= 0.0F && jitter <= 0.2F, label, "rowJitterFraction", jitter, "from 0 to 0.2");
        // Compared in whole thousandths, so 0.4 less 0.3 is not under 0.1 by a float's rounding.
        const long staggerThousandths = std::lround(stagger * 1000.0F);
        const long jitterThousandths = std::lround(jitter * 1000.0F);
        require(staggerThousandths - jitterThousandths >= 100 && staggerThousandths + jitterThousandths <= 900, label,
                "rowJitterFraction", jitter, "at most rowStaggerFraction less 0.1, and at most 0.9 less rowStaggerFraction");
    };
    for (const MaterialPatterns& material : patterns.materials) {
        if (material.hasFloor) {
            const std::string label = material.name + " floor";
            if (material.floor.palette.size() != 1) {
                refuse(label + " palette must hold exactly one colour, the floor's, got " + std::to_string(material.floor.palette.size()));
            }
            checkPattern(label, material.floor);
        }
        if (material.hasWall) {
            const std::string label = material.name + " wall";
            if (material.wall.palette.empty()) {
                refuse(label + " palette must hold one or more colours, got 0");
            }
            checkPattern(label, material.wall);
        }
    }
    return found;
}

std::vector<ValidationError> ConfigValidator::validateRendering(const RenderingConfig& rendering) {
    std::vector<ValidationError> found;
    const auto require = [&](bool ok, const char* name, float value, const char* bound) {
        if (!ok) {
            found.push_back({"ConstructionRendering", std::string(name) + " must be " + bound + ", got " + std::to_string(value), ""});
        }
    };
    const auto requirePositivePixels = [&](const char* name, float value) { require(value > 0.0F, name, value, "positive"); };
    const auto requireOpacity = [&](const char* name, float value) { require(value >= 0.0F && value <= 1.0F, name, value, "in [0, 1]"); };
    const auto requireDecimals = [&](const char* name, int value) {
        require(value >= 0 && value <= 6, name, static_cast<float>(value), "in [0, 6]");
    };
    // A line width in logical pixels (walls-with-height 3.5).
    const auto requireWidth = [&](const char* name, float value) { require(value > 0.0F && value <= 16.0F, name, value, "in (0, 16]"); };
    const auto requireRamp = [&](const char* minimumName, float minimum, const char* maximumName, float maximum) {
        requireOpacity(minimumName, minimum);
        requireOpacity(maximumName, maximum);
        require(minimum <= maximum, minimumName, minimum, "at most its maximum");
    };

    const PreviewStyle& p = rendering.preview;
    requirePositivePixels("guideWidth", p.guideWidth);
    require(p.guideDashPx >= 0.0F, "guideDashPx", p.guideDashPx, "non-negative");
    requirePositivePixels("guideGapPx", p.guideGapPx);
    requireOpacity("guideOpacity", p.guideOpacity);
    requireOpacity("markerOpacity", p.markerOpacity);
    requireOpacity("removalFillAlpha", p.removalFillAlpha);
    requireDecimals("guideDistanceDecimals", p.guideDistanceDecimals);
    requireDecimals("angleReadoutDecimals", p.angleReadoutDecimals);
    requirePositivePixels("guideLabelPx", p.guideLabelPx);
    requirePositivePixels("rightAngleMarkerPx", p.rightAngleMarkerPx);
    requirePositivePixels("guideCrossingDotPx", p.guideCrossingDotPx);
    requirePositivePixels("cursorRadiusPx", p.cursorRadiusPx);
    // The preview draws it as given, so it carries no transparency of its own.
    require(p.subtractColor.a == 1.0F, "subtractColor", p.subtractColor.a, "opaque (alpha FF)");

    const BlueprintStyle& blueprint = rendering.blueprint;
    requireOpacity("Blueprint lineAlpha", blueprint.lineAlpha);
    requireWidth("Blueprint lineWidth", blueprint.lineWidth);

    const FoundationStyle& f = rendering.foundation;
    requireRamp("Foundation progressAlphaMin", f.progressAlphaMin, "Foundation progressAlphaMax", f.progressAlphaMax);

    const FieldStyle& field = rendering.field;
    requireOpacity("Field lineAlpha", field.lineAlpha);
    requireWidth("Field lineWidth", field.lineWidth);
    requireOpacity("Field fillAlpha", field.fillAlpha);
    requireOpacity("Field rowLineAlpha", field.rowLineAlpha);
    requireWidth("Field rowLineWidth", field.rowLineWidth);

    requireOpacity("TilledGround furrowStrength", rendering.tilledGround.furrowStrength);
    requireOpacity("TilledGround sownFurrowStrength", rendering.tilledGround.sownFurrowStrength);
    requireOpacity("TilledGround stubbleStrength", rendering.tilledGround.stubbleStrength);
    // Each straw is four vertices or more of its patch's mesh.
    const float straws = rendering.tilledGround.stubbleStrawsPerSquareMeter;
    require(straws >= 0.0F && straws <= 40.0F, "TilledGround stubbleStrawsPerSquareMeter", straws, "in [0, 40]");
    const float strawRows = rendering.tilledGround.stubbleRowMeters;
    require(strawRows >= 0.4F && strawRows <= 5.0F, "TilledGround stubbleRowMeters", strawRows, "in [0.4, 5]");

    const WallStyle& w = rendering.wall;
    requireWidth("Wall outlineWidthBuilt", w.outlineWidthBuilt);

    const OpeningStyle& o = rendering.opening;
    requireWidth("Opening outlineWidthBuilt", o.outlineWidthBuilt);
    requireOpacity("Opening fillAlpha", o.fillAlpha);
    requireOpacity("Opening outlineAlpha", o.outlineAlpha);
    requireOpacity("Opening outlineDarken", o.outlineDarken);
    require(o.jambWidth > 0.0F && o.jambWidth < 0.5F, "Opening jambWidth", o.jambWidth, "in (0, 0.5)");
    requireOpacity("Opening jambDarken", o.jambDarken);
    requireOpacity("Opening jambAlpha", o.jambAlpha);
    require(o.glassInset > 0.0F && o.glassInset < 0.5F, "Opening glassInset", o.glassInset, "in (0, 0.5)");
    require(o.mullionSpacingMeters > 0.0F && o.mullionSpacingMeters <= 5.0F, "Opening mullionSpacingMeters", o.mullionSpacingMeters, "in (0, 5]");
    requireOpacity("Opening mullionAlpha", o.mullionAlpha);
    requireOpacity("Opening ghostAlpha", o.ghostAlpha);

    requireOpacity("RoomShade fillAlpha", rendering.roomShade.fillAlpha);
    return found;
}

bool ConfigValidator::validateAll() {
    clearErrors();

    bool valid = true;

    if (!validatePriorityConfig()) {
        LOG_ERROR(Engine, "PriorityConfig validation failed");
        valid = false;
    }

    // Construction config is optional at this call site; only validate if loaded.
    if (ConstructionRegistry::Get().materialsLoaded() ||
        ConstructionRegistry::Get().constraintsLoaded() ||
        ConstructionRegistry::Get().snappingLoaded()) {
        if (!validateConstruction()) {
            LOG_ERROR(Engine, "Construction config validation failed");
            valid = false;
        }
    }

    if (MoodConfig::Get().loaded() && !validateMood(MoodConfig::Get())) {
        LOG_ERROR(Engine, "Mood config validation failed");
        valid = false;
    }

    if (MemoryConfig::Get().loaded() && !validateMemory(MemoryConfig::Get())) {
        LOG_ERROR(Engine, "Memory config validation failed");
        valid = false;
    }

    if (TerrainConfig::Get().loaded() && !validateTerrain(TerrainConfig::Get())) {
        LOG_ERROR(Engine, "Terrain config validation failed");
        valid = false;
    }

    // Log all errors
    for (const auto& error : errors) {
        LOG_ERROR(Engine, "[%s] %s\n  %s",
                 error.source.c_str(),
                 error.message.c_str(),
                 error.context.c_str());
    }

    if (valid) {
        LOG_INFO(Engine, "All configs validated successfully");
    } else {
        LOG_ERROR(Engine, "Config validation failed with %zu error(s)", errors.size());
    }

    return valid;
}

const std::vector<ValidationError>& ConfigValidator::getErrors() {
    return errors;
}

size_t ConfigValidator::getErrorCount() {
    return errors.size();
}

void ConfigValidator::clearErrors() {
    errors.clear();
}

void ConfigValidator::addError(const std::string& source, const std::string& message,
                              const std::string& context) {
    errors.push_back({source, message, context});
}

} // namespace assets
