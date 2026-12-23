#include "assets/NamedFiles.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <system_error>

namespace assets {

	namespace {

		/// A component up to its first dot or colon, without trailing spaces, in capitals: what Windows compares.
		std::string deviceStem(std::string_view component) {
			std::string stem(component.substr(0, component.find_first_of(".:")));
			while (!stem.empty() && stem.back() == ' ') {
				stem.pop_back();
			}
			std::ranges::transform(stem, stem.begin(), [](char character) {
				return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
			});
			return stem;
		}

		bool isDevice(std::string_view component) {
			constexpr std::array<std::string_view, 6> kNamed = {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
			// The superscript digits are ports to Windows too.
			constexpr std::array<std::string_view, 12> kPorts = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "\xC2\xB9", "\xC2\xB2", "\xC2\xB3"};

			const std::string stem = deviceStem(component);
			if (std::ranges::find(kNamed, std::string_view(stem)) != kNamed.end()) {
				return true;
			}
			return (stem.starts_with("COM") || stem.starts_with("LPT")) &&
				   std::ranges::find(kPorts, std::string_view(stem).substr(3)) != kPorts.end();
		}

		/// Whether `file` is a path below `folder`, by their components.
		bool isBelow(const std::filesystem::path& file, const std::filesystem::path& folder) {
			const auto [inFolder, inFile] = std::mismatch(folder.begin(), folder.end(), file.begin(), file.end());
			// A folder written with a trailing slash ends in an empty component.
			return (inFolder == folder.end() || inFolder->empty()) && inFile != file.end();
		}

	} // namespace

	bool namesWindowsDevice(const std::string& name) {
		std::string_view rest = name;
		while (true) {
			const std::size_t slash = rest.find_first_of("/\\");
			if (isDevice(rest.substr(0, slash))) {
				return true;
			}
			if (slash == std::string_view::npos) {
				return false;
			}
			rest.remove_prefix(slash + 1);
		}
	}

	bool systemEncodes(const std::filesystem::path& path) {
		try {
			static_cast<void>(path.string());
			return true;
		} catch (const std::system_error&) {
			return false;
		}
	}

	bool NamedFiles::staysInside(const std::filesystem::path& file, const std::filesystem::path& folder) {
		std::error_code failed;
		auto			followed = followedFolders.find(folder);
		if (followed == followedFolders.end()) {
			const std::filesystem::path resolved = std::filesystem::weakly_canonical(folder, failed);
			if (failed) {
				return false;
			}
			followed = followedFolders.emplace(folder, resolved).first;
		}
		const std::filesystem::path resolved = std::filesystem::weakly_canonical(file, failed);
		return !failed && isBelow(resolved, followed->second);
	}

	NamedFiles::Resolved NamedFiles::resolve(const Args& args) {
		constexpr std::string_view kPrefix = kSharedFilePrefix;
		if (namesWindowsDevice(args.written)) {
			return {.path = {}, .problem = "names a Windows device, not a file"};
		}
		const bool isShared = args.written.starts_with(kPrefix);
		if (isShared && args.shared.has_value() && args.shared->empty()) {
			return {.path = {}, .problem = "is a shared file, and no shared scripts folder is configured"};
		}
		const Resolved outside{.path = {}, .problem = isShared && args.shared.has_value() ? "is outside the shared folder" : "is outside the item's folder"};
		if (isShared && !args.shared.has_value()) {
			return outside;
		}
		try {
			const std::filesystem::path	 written(isShared ? args.written.substr(kPrefix.size()) : args.written);
			const std::filesystem::path& folder = isShared ? *args.shared : args.folder;
			if (written.has_root_path()) {
				return outside;
			}
			// Where '..' leads after a link differs by platform, and by whether the path was tidied first.
			if (std::ranges::find(written, std::filesystem::path("..")) != written.end()) {
				return {.path = {}, .problem = "goes up a folder with '..', which a def's file name may not"};
			}
			const std::filesystem::path file = folder / written;
			if (!staysInside(file, folder)) {
				return outside;
			}
			return {.path = file, .problem = {}};
		} catch (const std::system_error&) { // text that is no name in the system's encoding
			return {.path = {}, .problem = "can't be a file's name: its text isn't valid in the system's encoding"};
		}
	}

} // namespace assets
