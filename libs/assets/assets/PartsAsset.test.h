#pragma once

// Fixtures for parts defs (rotatable-placed-items.md): defs and drawings written to a temp folder, loaded through the
// registry with the test view config (kTestViewXml in AssetRegistry.test.h). Shared by PartsAsset.test.cpp and ItemView.test.cpp.

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/AssetValidator.h"
#include "assets/PartsAsset.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace assets::parts_fixtures {

	inline std::string number(float value) {
		char buffer[32];
		std::snprintf(buffer, sizeof(buffer), "%g", static_cast<double>(value));
		return buffer;
	}

	// An SVG whose viewBox has the proportions of width x height (100 units a metre), filled edge to edge.
	inline std::string svg(float width, float height, const std::string& inner = "") {
		const std::string boxWidth = number(width * 100.0F);
		const std::string boxHeight = number(height * 100.0F);
		return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + boxWidth + " " + boxHeight + "\"><rect x=\"0\" y=\"0\" width=\"" +
			   boxWidth + "\" height=\"" + boxHeight + "\" fill=\"#808080\"/>" + inner + "</svg>";
	}

	// An SVG of width x height metres (100 units a metre) holding only `inner`.
	inline std::string bareSvg(float width, float height, const std::string& inner) {
		return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + number(width * 100.0F) + " " + number(height * 100.0F) + "\">" + inner + "</svg>";
	}

	inline std::string partsDef(const std::string& name, const std::string& inner) {
		return "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" + name + "</defName><assetType>parts</assetType>" + inner +
			   "</AssetDef></AssetDefinitions>";
	}

	inline std::string rect(float minX, float minY, float maxX, float maxY) {
		return "<rect minX=\"" + number(minX) + "\" minY=\"" + number(minY) + "\" maxX=\"" + number(maxX) + "\" maxY=\"" + number(maxY) + "\"/>";
	}

	// A plain block part: a rect footprint, a height, plain colours.
	inline std::string block(const std::string& name, float minX, float minY, float maxX, float maxY, float bottom, float top, const std::string& extra = "") {
		return "<part name=\"" + name + "\"><footprint>" + rect(minX, minY, maxX, maxY) + "</footprint><height bottom=\"" + number(bottom) +
			   "\" top=\"" + number(top) + "\"/><top color=\"#9A6A3F\"/>" + (top > bottom ? "<sides color=\"#9A6A3F\"/>" : "") + extra + "</part>";
	}

	inline std::string place(const std::string& part, float x = 0.0F, float y = 0.0F, float turnDegrees = 0.0F) {
		return "<place part=\"" + part + "\" x=\"" + number(x) + "\" y=\"" + number(y) + "\" turnDegrees=\"" + number(turnDegrees) + "\"/>";
	}

	class PartsTest : public ::testing::Test {
	  protected:
		void SetUp() override { ASSERT_TRUE(loadTestViewConfig()); }
		void TearDown() override { AssetRegistry::Get().clearDefinitions(); }

		// Loads the folder with `checks`: the asset tools' by default, so a fixture is validated as an author sees it.
		const AssetDefinition* load(const std::string& name, AssetChecks checks = AssetChecks::Authoring) {
			AssetRegistry& registry = AssetRegistry::Get();
			registry.clearDefinitions();
			registry.loadDefinitionsFromFolder(folder.root.string(), checks);
			return registry.getDefinition(name);
		}

		void writeDef(const std::string& name, const std::string& inner) { folder.write(name + "/" + name + ".xml", partsDef(name, inner)); }

		std::vector<std::string> issues(const std::string& defName, Severity severity = Severity::Error) const {
			std::vector<std::string> out;
			for (const ValidationIssue& issue : AssetRegistry::Get().getValidationReport().issues) {
				if (issue.defName == defName && issue.severity == severity) {
					out.push_back(issue.message);
				}
			}
			return out;
		}

		::testing::AssertionResult hasIssue(const std::string& defName, const std::string& part, Severity severity = Severity::Error) const {
			const std::vector<std::string> found = issues(defName, severity);
			if (std::any_of(found.begin(), found.end(), [&](const std::string& message) { return message.find(part) != std::string::npos; })) {
				return ::testing::AssertionSuccess();
			}
			std::string all;
			for (const std::string& message : found) {
				all += "\n  " + message;
			}
			return ::testing::AssertionFailure() << "no issue containing '" << part << "' for " << defName << "; got:" << all;
		}

		// An SVG of `columns` x `rows` 2-unit squares, `across` and `down` units apart, a filled path every 26 down a column: four
		// vertices a square, so a face's vertex count is set by its square count, in paths small enough to fill quickly.
		static std::string squaresSvg(int width, int height, int columns, int rows, int across, int down) {
			std::string paths;
			for (int column = 0; column < columns; ++column) {
				paths += "<path fill=\"#808080\" d=\"";
				for (int row = 0; row < rows; ++row) {
					paths += row > 0 && row % 26 == 0 ? "\"/><path fill=\"#808080\" d=\"" : "";
					paths += "M" + std::to_string(column * across) + " " + std::to_string(row * down) + "h2v2h-2z";
				}
				paths += "\"/>";
			}
			return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + std::to_string(width) + " " + std::to_string(height) +
				   "\">" + paths + "</svg>";
		}

		// A 1 m x 0.6 m box whose right face, and back face unless `rightOnly`, carry 13,000 squares each (52,000 vertices),
		// every drawing within rule 13's budgets. At 0 degrees neither face shows and the view is small; from 15 to 165 the
		// right one shows, past rule 12's stop limit and under the view limit; at 135 the back shows too, past the view limit.
		// Placed turned `turnDegrees`, which moves all of that round by as much.
		void writeOverflowingBox(const std::string& name, bool rightOnly = false, float turnDegrees = 0.0F) {
			folder.write(name + "/right.svg", squaresSvg(600, 1000, 100, 130, 6, 7));
			folder.write(name + "/back.svg", rightOnly ? squaresSvg(1000, 1000, 1, 1, 10, 7) : squaresSvg(1000, 1000, 100, 130, 10, 7));
			writeDef(
				name,
				"<detailLevels>8, 24, 80</detailLevels><parts><part name=\"box\"><footprint>" + rect(-0.5F, -0.3F, 0.5F, 0.3F) +
					"</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#808080\"/><sides color=\"#808080\"><face side=\"right\" drawing=\"right.svg\"/>"
					"<face side=\"back\" drawing=\"back.svg\"/></sides></part></parts><placements>" + place("box", 0.0F, 0.0F, turnDegrees) + "</placements>"
			);
		}

		// The workbench of section 4.4, every drawing at its face's proportions.
		void writeWorkbench(const std::string& extraParts = "", const std::string& extraPlacements = "") {
			const std::string dir = "Workbench/";
			folder.write(dir + "carcass-front.svg", svg(2.84F, 0.72F));
			folder.write(dir + "carcass-back.svg", svg(2.84F, 0.72F));
			folder.write(dir + "carcass-end.svg", svg(0.84F, 0.72F));
			folder.write(dir + "worktop-top.svg", svg(3.0F, 1.0F, "<g data-lod=\"60\"><rect x=\"10\" y=\"10\" width=\"20\" height=\"20\" fill=\"#000\"/></g>"));
			folder.write(dir + "worktop-end.svg", svg(1.0F, 0.08F));
			folder.write(dir + "vise-top.svg", svg(0.32F, 0.3F));
			folder.write(dir + "vise-front.svg", svg(0.32F, 0.18F));
			folder.write(dir + "vise-end.svg", svg(0.3F, 0.18F));
			folder.write(dir + "toolbox-top.svg", svg(0.46F, 0.28F));
			folder.write(dir + "toolbox-front.svg", svg(0.46F, 0.2F));
			folder.write(dir + "toolbox-back.svg", svg(0.46F, 0.2F));
			folder.write(dir + "toolbox-end.svg", svg(0.28F, 0.2F));
			writeDef(
				"Workbench",
				"<category>Furniture</category><handsRequired>2</handsRequired><capabilities><craftable/></capabilities>"
				"<detailLevels>8, 24, 60</detailLevels><parts>"
				"<part name=\"carcass\"><footprint>" + rect(-1.42F, -0.42F, 1.42F, 0.42F) + "</footprint><height bottom=\"0\" top=\"0.72\"/>"
				"<top color=\"#9A6A3F\"/><sides color=\"#9A6A3F\"><face side=\"front\" drawing=\"carcass-front.svg\"/>"
				"<face side=\"back\" drawing=\"carcass-back.svg\"/><face side=\"left right\" drawing=\"carcass-end.svg\"/></sides></part>"
				"<part name=\"worktop\"><footprint>" + rect(-1.5F, -0.5F, 1.5F, 0.5F) + "</footprint><height bottom=\"0.72\" top=\"0.8\"/>"
				"<top drawing=\"worktop-top.svg\"/><sides color=\"#B38654\"><face side=\"left right\" drawing=\"worktop-end.svg\"/></sides></part>"
				"<part name=\"vise\"><footprint>" + rect(-0.16F, -0.15F, 0.16F, 0.15F) + "</footprint><height bottom=\"0.8\" top=\"0.98\"/>"
				"<top drawing=\"vise-top.svg\"/><sides color=\"#8D9193\"><face side=\"front back\" drawing=\"vise-front.svg\"/>"
				"<face side=\"left right\" drawing=\"vise-end.svg\"/></sides></part>"
				"<part name=\"toolbox\"><footprint>" + rect(-0.23F, -0.14F, 0.23F, 0.14F) + "</footprint><height bottom=\"0.8\" top=\"1.0\"/>"
				"<top drawing=\"toolbox-top.svg\"/><sides color=\"#8B4A37\"><face side=\"front\" drawing=\"toolbox-front.svg\"/>"
				"<face side=\"back\" drawing=\"toolbox-back.svg\"/><face side=\"left right\" drawing=\"toolbox-end.svg\"/></sides></part>" +
					extraParts + "</parts><placements>" + place("carcass") + place("worktop") + place("vise", 1.18F, 0.39F) +
					place("toolbox", -1.09F, -0.28F) + extraPlacements + "</placements>"
				"<useAreas>" + rect(-1.2F, 0.5F, 1.2F, 1.2F) + "</useAreas><clearance>" + rect(-1.5F, 0.5F, 1.5F, 1.2F) + "</clearance>"
			);
		}

		TempAssetFolder folder;
	};

} // namespace assets::parts_fixtures
