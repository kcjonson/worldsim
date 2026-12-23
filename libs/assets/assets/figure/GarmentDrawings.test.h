#pragma once

// Garments drawn on slots, as the XML and SVG text of a garment's folder. The tests write each to a folder of their own
// and load it from there. None is shipped.

#include "assets/AssetValidator.h"
#include "assets/PartsAsset.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureLoader.h"
#include "assets/figure/GarmentCut.h"

#include <pugixml.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace assets {

	struct TestDrawing {
		std::string file;
		std::string viewBox; ///< width and height
		std::string shapes;
	};

	struct TestGarment {
		std::string				 name;
		std::string				 main;	  ///< the colour of what it is made of, #RRGGBB
		std::string				 garment; ///< the <garment> element
		std::vector<TestDrawing> drawings;
	};

	inline const std::string kBodySize = "200 260";
	inline const std::string kArmSize = "100 240";
	inline const std::string kHandSize = "100 140";
	inline const std::string kLegSize = "100 330";
	inline const std::string kFootSize = "100 180";
	inline const std::string kLegsSize = "200 300";
	inline const std::string kHeadSize = "200 200";

	inline std::vector<TestGarment> testGarments() {
		const std::string jacketArm = R"(<path data-color="main" d="M0,0 H100 V226 H0 Z"/><path data-color="lapel" d="M0,212 H100 V226 H0 Z"/>)";
		const std::string stripes = R"(M0,18 H200 V31 H0 Z M0,48 H200 V61 H0 Z M0,78 H200 V91 H0 Z M0,108 H200 V121 H0 Z M0,138 H200 V151 H0 Z M0,168 H200 V181 H0 Z M0,198 H200 V211 H0 Z)";
		const std::string stripedBody = R"(<path data-color="main" d="M0,0 H200 V240 H0 Z"/><path data-color="stripe" d=")" + stripes + R"( M0,228 H200 V240 H0 Z"/>)";
		// An arm's top is one point, the ball of the shoulder, so its first stripe is a cap on it.
		const std::string stripedArm = R"svg(<path data-color="main" d="M0,0 H100 V232 H0 Z"/><g transform="scale(0.5,1)"><path data-color="stripe" d="M0,0 H200 V4 H0 Z )svg" + stripes + R"("/></g>)";
		const std::string trouserSeat = R"(<path data-color="main" d="M0,160 H200 V260 H0 Z"/><path data-color="belt" d="M0,160 H200 V172 H0 Z"/>)";
		const std::string trouserLeg = R"(<path data-color="main" d="M0,0 H100 V330 H0 Z"/><path data-color="crease" data-lod="48" d="M48,40 H52 V330 H48 Z"/>)";
		const std::string glove = R"(<path data-color="main" d="M0,0 H100 V140 H0 Z"/><path data-color="cuff" d="M0,0 H100 V16 H0 Z"/>)";
		const std::string bootLeg = R"(<path data-color="main" d="M0,235 H100 V330 H0 Z"/><path data-color="cuff" d="M0,225 H100 V241 H0 Z"/>)";
		const std::string coatArm = R"(<path data-color="main" d="M0,0 H100 V232 H0 Z"/><path data-color="trim" d="M0,212 H100 V232 H0 Z"/>)";
		const std::string dressBody = R"(<path data-color="main" d="M0,0 H200 V260 H0 Z"/><path data-color="trim" d="M0,160 H200 V176 H0 Z"/>)";
		const std::string dressLegs = R"(<path data-color="main" d="M0,0 H200 V300 H0 Z"/><path data-color="trim" d="M0,262 H200 V282 H0 Z"/>)";
		const std::string skirtBody = R"(<path data-color="main" d="M0,165 H200 V260 H0 Z"/>)";
		const std::string skirtLegs = R"(<path data-color="main" d="M0,0 H200 V145 H0 Z"/>)";
		// A ring round the head, higher in front than behind: a ring's edge is a curve on its drawing, and straight it would kink at the seam.
		const std::string bandFront = R"(<path data-color="main" d="M25,21.6 L33.9,24.9 C54,31 77,33.3 100,33.3 C123,33.3 146,31 166.1,24.9 L175,21.6 L205,63.2 H-5 Z"/>)";
		const std::string bandBack = R"(<path data-color="main" d="M31,16 L33.9,24.9 C43,46 70,62.2 100,62.2 C130,62.2 157,46 166.1,24.9 L169,16 L201,54 L193,63.2 C170,81 135,91.1 100,91.1 C65,91.1 30,81 7,63.2 L-1,54 Z"/>)";
		return {
			{
				"TuxedoShirt",
				"#F3EFE6",
				R"(<garment fits="Human" kind="shirt" places="body" layer="Clothes" materialGroup="cloth">
					<color name="main"/><color name="tie" value="#8E2430"/><color name="fold" shade="0.85"/>
					<slot name="body" loose="0.012"/><slot name="left-arm" loose="0.011 0.014" back="plain"/><slot name="right-arm" mirror="left-arm"/></garment>)",
				{
					{"body-front.svg", kBodySize,
					 R"(<path data-color="main" d="M0,0 H200 V178 H0 Z"/>
						<path data-color="fold" data-lod="48" fill="none" stroke="#000000" stroke-width="2" d="M84,20 V178 M92,20 V178 M108,20 V178 M116,20 V178"/>
						<g data-lod="48" fill="#171B27"><circle cx="100" cy="60" r="3.5"/><circle cx="100" cy="90" r="3.5"/><circle cx="100" cy="120" r="3.5"/></g>
						<path data-color="tie" d="M100,26 L78,14 L78,40 Z"/><path data-color="tie" d="M100,26 L122,14 L122,40 Z"/>
						<circle data-lod="48" fill="#6C1822" cx="100" cy="27" r="5"/>)"},
					{"body-back.svg", kBodySize, R"(<path data-color="main" d="M0,0 H200 V178 H0 Z"/>)"},
					{"left-arm-front.svg", kArmSize, R"(<path data-color="main" d="M0,0 H100 V238 H0 Z"/>)"},
				},
			},
			{
				"TuxedoJacket",
				"#343B4E",
				R"(<garment fits="Human" kind="jacket" places="body legs" layer="Over" materialGroup="cloth">
					<color name="main"/><color name="lapel" value="#171B27"/><color name="seam" shade="0.6"/>
					<slot name="body" loose="0.028"/><slot name="legs" loose="0.028 0.034" sides="back"/><slot name="left-arm" loose="0.024 0.030"/><slot name="right-arm" mirror="left-arm"/></garment>)",
				{
					{"body-front.svg", kBodySize,
					 R"(<g data-color="main"><path d="M0,0 L68,0 Q80,80 97,146 Q84,176 44,196 L0,206 Z"/><path d="M200,0 L132,0 Q120,80 103,146 Q116,176 156,196 L200,206 Z"/></g>
						<g data-color="lapel"><path d="M68,0 L48,0 L34,58 L50,64 L42,74 L97,146 Q80,80 68,0 Z"/><path d="M132,0 L152,0 L166,58 L150,64 L158,74 L103,146 Q120,80 132,0 Z"/></g>
						<path data-lod="48" fill="#F3EFE6" d="M160,92 L176,88 L178,98 L162,101 Z"/>
						<g data-lod="48" fill="#C9A24A"><circle cx="84" cy="150" r="4"/><circle cx="116" cy="150" r="4"/><circle cx="78" cy="166" r="4"/><circle cx="122" cy="166" r="4"/></g>)"},
					{"body-back.svg", kBodySize,
					 R"(<path data-color="main" d="M0,0 L200,0 L200,206 L164,214 L164,260 L36,260 L36,214 L0,206 Z"/><path data-color="lapel" d="M20,0 L180,0 L150,16 L50,16 Z"/>
						<g data-lod="48" data-color="seam" fill="none" stroke="#000000" stroke-width="3"><path d="M100,16 L100,260"/><path d="M22,60 Q66,110 62,260"/><path d="M178,60 Q134,110 138,260"/></g>
						<g data-lod="48" fill="#C9A24A"><circle cx="72" cy="214" r="5"/><circle cx="128" cy="214" r="5"/></g>)"},
					{"legs-back.svg", kLegsSize,
					 R"(<g data-color="main"><path d="M36,0 L99,0 Q97,90 86,300 L60,300 Q46,150 36,0 Z"/><path d="M164,0 L101,0 Q103,90 114,300 L140,300 Q154,150 164,0 Z"/></g>
						<g data-lod="48" data-color="seam" fill="none" stroke="#000000" stroke-width="3"><path d="M62,0 L74,290"/><path d="M138,0 L126,290"/></g>)"},
					{"left-arm-front.svg", kArmSize, jacketArm},
					{"left-arm-back.svg", kArmSize, jacketArm + R"(<g data-lod="48" fill="#C9A24A"><circle cx="22" cy="204" r="4"/><circle cx="22" cy="192" r="4"/></g>)"},
				},
			},
			{
				"StripedShirt",
				"#F3EFE6",
				R"(<garment fits="Human" kind="shirt" places="body" layer="Clothes" materialGroup="cloth">
					<color name="main"/><color name="stripe" value="#8E2430"/>
					<slot name="body" loose="0.014"/><slot name="left-arm" bare="true"/><slot name="right-arm" loose="0.013 0.016"/></garment>)",
				{
					{"body-front.svg", kBodySize, stripedBody},
					{"body-back.svg", kBodySize, stripedBody},
					{"right-arm-front.svg", kArmSize, stripedArm},
					{"right-arm-back.svg", kArmSize, stripedArm},
				},
			},
			{
				"SlotTrousers",
				"#5B5F6C",
				R"(<garment fits="Human" kind="trousers" places="legs" layer="Clothes" materialGroup="cloth">
					<color name="main"/><color name="belt" value="#3A2E26"/><color name="crease" shade="0.8"/>
					<slot name="body" loose="0.014"/><slot name="left-leg" loose="0.014 0.024"/><slot name="right-leg" mirror="left-leg"/></garment>)",
				{
					{"body-front.svg", kBodySize, trouserSeat},
					{"body-back.svg", kBodySize, trouserSeat},
					{"left-leg-front.svg", kLegSize, trouserLeg},
					{"left-leg-back.svg", kLegSize, trouserLeg},
				},
			},
			{
				"SlotGloves",
				"#7A5230",
				R"(<garment fits="Human" kind="gloves" places="hands" layer="Clothes" materialGroup="cloth">
					<color name="main"/><color name="cuff" shade="0.7"/>
					<slot name="left-hand" loose="0.007"/><slot name="right-hand" mirror="left-hand"/></garment>)",
				{{"left-hand-front.svg", kHandSize, glove}, {"left-hand-back.svg", kHandSize, glove}},
			},
			{
				"SlotBoots",
				"#6B4226",
				R"(<garment fits="Human" kind="boots" places="feet" layer="Clothes" materialGroup="cloth">
					<color name="main"/><color name="cuff" value="#8A5A36"/><color name="sole" shade="0.54"/>
					<slot name="left-leg" loose="0.02"/><slot name="right-leg" mirror="left-leg"/><slot name="left-foot" loose="0.014"/><slot name="right-foot" mirror="left-foot"/></garment>)",
				{
					{"left-leg-front.svg", kLegSize, bootLeg},
					{"left-leg-back.svg", kLegSize, bootLeg},
					{"left-foot-top.svg", kFootSize, R"(<path data-color="main" d="M0,0 H100 V180 H0 Z"/><path data-color="cuff" d="M0,138 H100 V146 H0 Z"/>)"},
					{"left-foot-sole.svg", kFootSize, R"(<path data-color="sole" d="M0,0 H100 V180 H0 Z"/>)"},
				},
			},
			{
				"SlotDress",
				"#A8553F",
				R"(<garment fits="Human" kind="dress" places="body legs" layer="Clothes" materialGroup="cloth"><color name="main"/><color name="trim" value="#E3C9A0"/></garment>)",
				{
					{"body-front.svg", kBodySize, dressBody},
					{"body-back.svg", kBodySize, dressBody},
					{"legs-front.svg", kLegsSize, dressLegs},
					{"legs-back.svg", kLegsSize, dressLegs},
				},
			},
			{
				"SlotSkirt",
				"#7C6A9C",
				R"(<garment fits="Human" kind="skirt" places="legs" layer="Clothes" materialGroup="cloth"><color name="main"/><slot name="body" loose="0.014"/><slot name="legs" loose="0.014 0.05"/></garment>)",
				{
					{"body-front.svg", kBodySize, skirtBody},
					{"body-back.svg", kBodySize, skirtBody},
					{"legs-front.svg", kLegsSize, skirtLegs},
					{"legs-back.svg", kLegsSize, skirtLegs},
				},
			},
			{
				"OpenCoat",
				"#46584A",
				R"(<garment fits="Human" kind="coat" places="body legs" layer="Over" materialGroup="cloth">
					<color name="main"/><color name="trim" value="#2C3A30"/>
					<slot name="body" loose="0.028"/><slot name="legs" loose="0.028 0.06"/><slot name="left-arm" loose="0.022 0.030"/><slot name="right-arm" mirror="left-arm"/></garment>)",
				{
					{"body-front.svg", kBodySize,
					 R"(<g data-color="main"><path d="M0,0 L62,0 L76,120 L76,260 L0,260 Z"/><path d="M200,0 L138,0 L124,120 L124,260 L200,260 Z"/></g>
						<g data-color="trim"><path d="M62,0 L42,0 L52,90 L76,120 Z"/><path d="M138,0 L158,0 L148,90 L124,120 Z"/></g>)"},
					{"body-back.svg", kBodySize, R"(<path data-color="main" d="M0,0 H200 V260 H0 Z"/><path data-color="trim" d="M0,165 H200 V178 H0 Z"/>)"},
					{"legs-front.svg", kLegsSize, R"(<g data-color="main"><path d="M0,0 L76,0 L76,45 L66,240 L0,240 Z"/><path d="M200,0 L124,0 L124,45 L134,240 L200,240 Z"/></g>)"},
					{"legs-back.svg", kLegsSize, R"(<path data-color="main" d="M0,0 H200 V240 H0 Z"/>)"},
					{"left-arm-front.svg", kArmSize, coatArm},
					{"left-arm-back.svg", kArmSize, coatArm},
				},
			},
			{
				"SlotHelmet",
				"#9AA4AC",
				R"(<garment fits="Human" kind="helmet" places="head" layer="Armour" materialGroup="metal">
					<color name="main"/><color name="trim" value="#6F7B85"/><color name="ridge" shade="1.26"/><slot name="head" loose="0.011"/></garment>)",
				{
					{"head-front.svg", kHeadSize,
					 R"(<path data-color="main" d="M0,0 H200 V152 L189,148 Q170,142 149,136 L149,92 Q148,67 128,63 H106 V112 H94 V63 H72 Q52,67 51,92 L51,136 Q30,142 11,148 L0,152 Z"/><path data-color="ridge" data-lod="24" d="M95,0 H105 V60 H95 Z"/>
						<path data-color="trim" data-lod="24" d="M0,152 L11,148 L51,136 V92 Q52,67 72,63 H128 Q148,67 149,92 V136 L189,148 L200,152 V146 L189,142 L155,131 V92 Q153,60 130,57 H70 Q47,60 45,92 V131 L11,142 L0,146 Z"/><path data-color="trim" data-lod="24" d="M94,60 H106 V112 H94 Z"/>)"},
					{"head-back.svg", kHeadSize,
					 R"(<path data-color="main" d="M0,0 H200 V153 L189,149 Q100,132 11,149 L0,153 Z"/><path data-color="ridge" data-lod="24" d="M95,0 H105 V134 H95 Z"/><path data-color="trim" data-lod="24" d="M0,146 L11,142 Q100,125 189,142 L200,146 V153 L189,149 Q100,132 11,149 L0,153 Z"/>)"},
				},
			},
			{
				"SlotCap",
				"#5E4A78",
				R"(<garment fits="Human" kind="cap" places="head" layer="Clothes" materialGroup="cloth">
					<color name="main"/><color name="cuff" shade="1.35"/><color name="rib" shade="0.75"/><slot name="head" loose="0.005"/></garment>)",
				{
					{"head-front.svg", kHeadSize,
					 R"(<path data-color="main" d="M0,0 H200 V114 H166 Q152,74 100,72 Q48,74 34,114 H0 Z"/><path data-color="cuff" data-lod="24" d="M0,92 H18 Q42,54 100,52 Q158,54 182,92 H200 V114 H166 Q152,74 100,72 Q48,74 34,114 H0 Z"/>
						<path data-color="rib" data-lod="96" fill="none" stroke="#000000" stroke-width="2" d="M100,0 V52 M70,0 L72,55 M40,10 L48,67 M130,0 L128,55 M160,10 L152,67"/>)"},
					{"head-back.svg", kHeadSize,
					 R"(<path data-color="main" d="M0,0 H200 V114 Q100,98 0,114 Z"/><path data-color="cuff" data-lod="24" d="M0,92 Q100,32 200,92 V114 Q100,98 0,114 Z"/>
						<path data-color="rib" data-lod="96" fill="none" stroke="#000000" stroke-width="2" d="M100,0 V62 M70,0 V65 M40,10 V73 M130,0 V65 M160,10 V73"/>)"},
				},
			},
			{
				"Headband",
				"#B5382E",
				R"(<garment fits="Human" kind="headband" places="head" layer="Clothes" materialGroup="cloth"><color name="main"/><slot name="head" loose="0.004"/></garment>)",
				{{"head-front.svg", kHeadSize, bandFront}, {"head-back.svg", kHeadSize, bandBack}},
			},
		};
	}

	inline std::string drawingText(const TestDrawing& drawing) {
		return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + drawing.viewBox + "\">" + drawing.shapes + "</svg>";
	}

	/// Two bands down a drawing with both edges of each toothed: few pieces, and a lot of drawn edge.
	inline std::string raggedBands(float width, float height, int teeth) {
		std::string shapes;
		for (const bool right : {false, true}) {
			std::string down;
			std::string up;
			for (int tooth = 0; tooth <= teeth; ++tooth) {
				const float in = tooth % 2 == 0 ? 0.0F : 0.06F;
				const auto	corner = [&](float across) {
					 return std::to_string(width * (right ? 1.0F - across : across)) + "," + std::to_string(height * static_cast<float>(tooth) / static_cast<float>(teeth)) + " ";
				};
				down += corner(0.40F + in);
				up.insert(0, corner(0.04F + in));
			}
			shapes += "<path data-color=\"main\" d=\"M" + down + up + "Z\"/>";
		}
		return shapes;
	}

	/// What every garment's def has beside its <garment>.
	inline constexpr const char* kGarmentItem = "<category>Clothing</category><item><stackSize>1</stackSize><mass>1</mass></item>"
												"<capabilities><carryable quantity=\"1\"/></capabilities>";

	/// Writes a garment's def and drawings to a folder of its name under `root`; the def's path.
	inline std::filesystem::path writeTestGarment(const std::filesystem::path& root, const TestGarment& garment) {
		const std::filesystem::path folder = root / garment.name;
		std::filesystem::create_directories(folder);
		const std::filesystem::path file = folder / (garment.name + ".xml");
		std::ofstream(file) << "<AssetDefinitions><AssetDef><defName>" << garment.name << "</defName><assetType>garment</assetType>"
							<< kGarmentItem << garment.garment << "</AssetDef></AssetDefinitions>";
		for (const TestDrawing& drawing : garment.drawings) {
			std::filesystem::create_directories((folder / drawing.file).parent_path());
			std::ofstream(folder / drawing.file) << drawingText(drawing);
		}
		return file;
	}

	/// Writes a garment under `root` and loads it from there, not yet cut. Null when it has an error.
	inline std::shared_ptr<const GarmentDef> loadTestGarment(const std::filesystem::path& root, const TestGarment& garment, ValidationReport& report) {
		const std::filesystem::path file = writeTestGarment(root, garment);
		pugi::xml_document			document;
		document.load_file(file.string().c_str());
		return loadGarment(document.child("AssetDefinitions").child("AssetDef"), file, garment.name, report);
	}

	/// Adds every test garment to `human`, cut for him; what is wrong with one goes in his report.
	inline void addTestGarments(HumanFigure& human, const std::filesystem::path& root) {
		for (const TestGarment& garment : testGarments()) {
			if (const std::shared_ptr<const GarmentDef> loaded = loadTestGarment(root, garment, human.report); loaded != nullptr) {
				human.garments[garment.name] = cutForHim(human, *loaded);
				human.mains[garment.name] = *parseRgbHexColor(garment.main);
			}
		}
	}

} // namespace assets
