#include "scenes/game/dev/UnmadeGround.h"

#include <cstddef>
#include <cstdio>

namespace world_sim {

	namespace {

		constexpr int		  kColumns = 64;
		constexpr int		  kRows = 36;
		constexpr std::size_t kFramesReserved = std::size_t{1} << 14; // two minutes at the 120 fps cap

	} // namespace

	float unmadeGroundShare(
		const world::WorldCamera& camera, const Screen& screen, const std::function<bool(world::ChunkCoordinate)>& groundDrawn
	) {
		int									 unmade = 0;
		std::optional<world::ChunkCoordinate> lastChunk;
		bool								 lastDrawn = false;
		for (int row = 0; row < kRows; ++row) {
			for (int column = 0; column < kColumns; ++column) {
				const float x = (static_cast<float>(column) + 0.5F) / static_cast<float>(kColumns) * static_cast<float>(screen.width);
				const float y = (static_cast<float>(row) + 0.5F) / static_cast<float>(kRows) * static_cast<float>(screen.height);
				const world::ChunkCoordinate chunk = camera.screenToWorld(x, y, screen.width, screen.height, screen.pixelsPerMeter).chunk();
				if (lastChunk != chunk) {
					lastChunk = chunk;
					lastDrawn = groundDrawn(chunk);
				}
				unmade += lastDrawn ? 0 : 1;
			}
		}
		return static_cast<float>(unmade) / static_cast<float>(kColumns * kRows);
	}

	std::optional<std::string> UnmadeGroundRecording::control(const std::map<std::string, std::string>& params, std::string& error) {
		const auto		  found = params.find("op");
		const std::string op = found != params.end() ? found->second : "";
		if (op == "start") {
			frames.clear();
			frames.reserve(kFramesReserved);
			lastFrame.reset();
			recording = true;
			return R"({"status":"ok","action":"unmadeground"})";
		}
		if (op != "stop") {
			error = "unmadeground: op must be start or stop";
			return std::nullopt;
		}
		if (!recording) {
			error = "unmadeground: nothing is being recorded";
			return std::nullopt;
		}
		recording = false;
		std::string json = R"({"frames":[)";
		for (const Frame& frame : frames) {
			char text[48];
			std::snprintf(
				text, sizeof(text), "%s[%.3f,%.5f]", json.back() == '[' ? "" : ",", static_cast<double>(frame.milliseconds),
				static_cast<double>(frame.share)
			);
			json += text;
		}
		return json + "]}";
	}

	void UnmadeGroundRecording::add(float share, std::chrono::steady_clock::time_point now) {
		if (lastFrame) {
			frames.push_back({.milliseconds = std::chrono::duration<float, std::milli>(now - *lastFrame).count(), .share = share});
		}
		lastFrame = now;
	}

} // namespace world_sim
