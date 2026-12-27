#include "Country.h"

#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace prototype {

	using geometry::globe::NavOutline;
	using geometry::globe::Place;

	namespace {

		constexpr std::uint32_t kMagic = 0x594E5443; // "CTNY"
		constexpr std::uint32_t kVersion = 1;

		// What a list is filled with before each is read.
		template <typename Item>
		Item blank() {
			if constexpr (std::is_same_v<Item, Place>) {
				return Place(0, 0, 0);
			} else if constexpr (std::is_same_v<Item, nav::globe::ObstacleKey>) {
				return {.place = blank<Place>()};
			} else if constexpr (std::is_same_v<Item, nav::globe::Obstacle>) {
				return {.key = blank<nav::globe::ObstacleKey>(), .outline = {}};
			} else if constexpr (std::is_same_v<Item, geometry::globe::DoorPortal>) {
				return {.a = blank<Place>(), .b = blank<Place>()};
			} else {
				return Item{};
			}
		}

		// One description of the file for both ways: `io` writes what it is given, or fills it in.
		class Writer {
		  public:
			explicit Writer(const std::filesystem::path& path)
				: out(path, std::ios::binary) {}

			template <typename Number>
			void number(Number& value) {
				static_assert(std::is_arithmetic_v<Number>);
				out.write(reinterpret_cast<const char*>(&value), sizeof value);
			}
			template <typename Item>
			std::size_t count(std::vector<Item>& items) {
				auto size = static_cast<std::uint32_t>(items.size());
				number(size);
				return size;
			}
			void place(Place& value) {
				for (const std::int64_t gap : {value.x - base.x, value.y - base.y, value.z - base.z}) {
					if (gap < std::numeric_limits<std::int32_t>::min() || gap > std::numeric_limits<std::int32_t>::max()) {
						throw std::runtime_error("a place too far from the middle of its country");
					}
					auto small = static_cast<std::int32_t>(gap);
					number(small);
				}
			}
			void finish() {
				if (!out.flush()) {
					throw std::runtime_error("the country could not be written");
				}
			}

			Place base{0, 0, 0};

		  private:
			std::ofstream out;
		};

		class Reader {
		  public:
			explicit Reader(const std::filesystem::path& path)
				: in(path, std::ios::binary) {
				if (!in) {
					throw std::runtime_error("no country at " + path.string() + ": run mesh-prototype-country first");
				}
			}

			template <typename Number>
			void number(Number& value) {
				if (!in.read(reinterpret_cast<char*>(&value), sizeof value)) {
					throw std::runtime_error("a country file ends early");
				}
			}
			template <typename Item>
			std::size_t count(std::vector<Item>& items) {
				std::uint32_t size = 0;
				number(size);
				items.assign(size, blank<Item>());
				return size;
			}
			void place(Place& value) {
				std::int32_t x = 0;
				std::int32_t y = 0;
				std::int32_t z = 0;
				number(x);
				number(y);
				number(z);
				value = Place(base.x + x, base.y + y, base.z + z);
			}
			void finish() {}

			Place base{0, 0, 0};

		  private:
			std::ifstream in;
		};

		template <typename Io>
		void ring(Io& io, std::vector<Place>& places) {
			io.count(places);
			for (Place& place : places) {
				io.place(place);
			}
		}

		template <typename Io>
		void flag(Io& io, bool& value) {
			auto byte = static_cast<std::uint8_t>(value ? 1 : 0);
			io.number(byte);
			value = byte != 0;
		}

		template <typename Io>
		void outline(Io& io, NavOutline& value) {
			ring(io, value.ring);
			flag(io, value.blocked);
			io.number(value.provenanceId);
			io.number(value.openingId);
			flag(io, value.holeCapable);
			flag(io, value.coverOnly);
			io.count(value.blockerGroup);
			for (std::int64_t& blocker : value.blockerGroup) {
				io.number(blocker);
			}
		}

		template <typename Io>
		void key(Io& io, nav::globe::ObstacleKey& value) {
			io.place(value.place);
			io.number(value.kind);
		}

		template <typename Io>
		void whole(Io& io, Country& country) {
			std::uint32_t magic = kMagic;
			std::uint32_t version = kVersion;
			io.number(magic);
			io.number(version);
			if (magic != kMagic || version != kVersion) {
				throw std::runtime_error("not a country file of this version: run mesh-prototype-country again");
			}
			std::int64_t radius = country.planet.radiusMillimeters();
			io.number(radius);
			country.planet = geometry::globe::Planet(radius);
			io.number(country.centre.x);
			io.number(country.centre.y);
			io.number(country.centre.z);
			io.base = country.centre;
			io.number(country.obstacleReachMeters);
			io.number(country.walkMeters);

			io.count(country.chunks);
			for (CountryChunk& chunk : country.chunks) {
				io.number(chunk.name.band);
				io.number(chunk.name.number);
				io.place(chunk.middle);
				flag(io, chunk.hasObstacles);
				ring(io, chunk.border);
				io.number(chunk.borderPoints);
				io.count(chunk.water);
				for (NavOutline& water : chunk.water) {
					outline(io, water);
				}
				io.count(chunk.obstacles);
				for (nav::globe::Obstacle& obstacle : chunk.obstacles) {
					key(io, obstacle.key);
					outline(io, obstacle.outline);
				}
			}

			io.count(country.buildings);
			for (Building& building : country.buildings) {
				io.place(building.middle);
				io.count(building.cleared);
				for (nav::globe::ObstacleKey& cleared : building.cleared) {
					key(io, cleared);
				}
				io.count(building.stages);
				for (nav::globe::StructureOutlines& stage : building.stages) {
					io.count(stage.walls);
					for (NavOutline& wall : stage.walls) {
						outline(io, wall);
					}
					io.count(stage.doors);
					for (geometry::globe::DoorPortal& door : stage.doors) {
						io.number(door.openingId);
						io.place(door.a);
						io.place(door.b);
						io.number(door.clearWidthMm);
					}
				}
			}
			io.finish();
		}

	} // namespace

	std::size_t Country::obstacleCount() const {
		std::size_t count = 0;
		for (const CountryChunk& chunk : chunks) {
			count += chunk.obstacles.size();
		}
		return count;
	}

	void saveCountry(const Country& country, const std::filesystem::path& path) {
		std::filesystem::create_directories(path.parent_path());
		Country copy = country;
		Writer	writer(path);
		whole(writer, copy);
	}

	Country loadCountry(const std::filesystem::path& path) {
		Country country;
		country.name = path.stem().string();
		Reader reader(path);
		whole(reader, country);
		return country;
	}

} // namespace prototype
