#pragma once

// StorageContents - what a storage container holds, as the Contents tab lists it (docs/design/ui/screens/storage-container.md):
// under its categories, one row for each stack of things that are exactly alike.

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <array>
#include <compare>
#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

	/// Everything that tells one thing in a container from another: two share a row only when it is all equal.
	struct ContentsKey {
		std::string	  defName;
		std::string	  material; // a defName; empty for a thing not made of one material
		ecs::EntityID owner = ecs::kInvalidEntity;
		auto		  operator<=>(const ContentsKey&) const = default;
	};

	struct ContentsRow {
		ContentsKey	  key;
		std::string	  label;
		std::uint32_t count = 0;
		std::string	  material; // as the player reads it; empty where the cell has a dash
		std::string	  owner;
		bool		  isGarment = false;
		ecs::EntityID opens = ecs::kInvalidEntity; // the garment or tool a press opens, the first of the row's; none for goods
		bool		  operator==(const ContentsRow&) const = default;
	};

	/// A column after Item and Count, left out while no row has anything in it.
	struct ContentsColumn {
		const char* heading;
		float		width;
		std::string ContentsRow::* cell;
	};
	inline constexpr std::array kContentsColumns{
		ContentsColumn{.heading = "Material", .width = 150.0F, .cell = &ContentsRow::material},
		ContentsColumn{.heading = "Owner", .width = 150.0F, .cell = &ContentsRow::owner},
	};

	struct ContentsCategory {
		assets::ItemCategory	 category = assets::ItemCategory::None;
		std::vector<ContentsRow> rows; // by name, then by material and owner
		[[nodiscard]] std::uint32_t count() const;
		bool					 operator==(const ContentsCategory&) const = default;
	};

	class StorageContents {
	  public:
		/// Reads the container again. True when what it lists has changed.
		bool refresh(
			const ecs::World&			 world,
			const assets::AssetRegistry& registry,
			ecs::EntityID				 container,
			const std::string&			 containerDefName
		);

		/// In the order the container's rules have them, any other after; none that is empty.
		[[nodiscard]] const std::vector<ContentsCategory>& categories() const { return listed; }

		/// The kContentsColumns with something in them.
		[[nodiscard]] std::vector<ContentsColumn> columns() const;

	  private:
		/// A stack as it was last read, which says whether anything has to be worked out again.
		struct SeenStack {
			std::string	  defName;
			std::uint32_t quantity = 0;
			ecs::EntityID item = ecs::kInvalidEntity;
			ecs::EntityID owner = ecs::kInvalidEntity;
		};

		std::vector<ContentsCategory> listed;
		std::vector<SeenStack>		  seen;
		ecs::EntityID				  seenContainer = ecs::kInvalidEntity;
		std::uint64_t				  seenGeneration = 0; // the registry's
	};

} // namespace world_sim
