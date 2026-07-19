// SPDX-FileCopyrightText:  2026-2026 duxcmd
// SPDX-License-Identifier: GPL-3.0-or-later
// platform_power.cpp — prints platform power draw in watts via Intel RAPL.
// Prefers the "psys" domain (full-platform, Skylake+ with PMIC), falls back
// to "package-*" (CPU package only) if psys is unavailable.
//
// Requires /sys/class/powercap/intel-rapl*/energy_uj to be world-readable
// (see accompanying udev rule) — no root needed at runtime.
//
// sudo nano /etc/udev/rules.d/90-rapl-permissions.rules
// SUBSYSTEM=="powercap", ACTION=="add", RUN+="/bin/chmod -R a+rX /sys%p"
// sudo udevadm control --reload-rules
// sudo udevadm trigger --action=add -s powercap
//
// Build: g++ -std=c++23 -Os -fno-exceptions -fno-rtti -s -o platform_power
// platform_power.cpp
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>

namespace fs = std::filesystem;

namespace rapl {

constexpr std::string_view kRaplDir    = "/sys/class/powercap";
constexpr std::string_view kZonePrefix = "intel-rapl:";

// half a second to collect
constexpr std::chrono::microseconds kSampleInterval{500'000};

struct Zone {
	fs::path path;
	std::string name;
};

constexpr double microjoules_to_watts(std::int64_t delta_uj,
                                      std::chrono::duration<double> dt) noexcept
{
	return (static_cast<double>(delta_uj) * 1e-6) / dt.count();
}
static_assert(microjoules_to_watts(1'000'000,
                                   std::chrono::duration<double>{1.0}) == 1.0);

// Handles the monotonic counter wrapping back to zero mid-measurement.
constexpr std::int64_t unwrap_delta(std::int64_t delta_uj,
                                    std::int64_t max_range_uj) noexcept
{
	return (delta_uj < 0 && max_range_uj > 0) ? delta_uj + max_range_uj
	                                          : delta_uj;
}

[[nodiscard]] std::optional<std::string> read_line(const fs::path& path)
{
	std::ifstream f{path};
	std::string line = {};

	if (!f || !std::getline(f, line)) {
		return {};
	}
	return line;
}

[[nodiscard]] std::optional<std::int64_t> read_i64(const fs::path& path)
{
	auto line = read_line(path);
	if (!line) {
		return {};
	}

	std::int64_t value = {};
	auto [ptr, ec]     = std::from_chars(line->data(),
	                                     line->data() + line->size(),
	                                     value);
	if (ec != std::errc{}) {
		return {};
	}
	return value;
}

// Scans top-level intel-rapl:N zones (skips sub-zones like intel-rapl:0:0),
// preferring psys over package. Uses the error_code overloads throughout
// so directory traversal never throws — keeps the whole program
// exception-free and buildable with -fno-exceptions.
[[nodiscard]] std::optional<Zone> find_best_zone()
{
	std::error_code ec;
	fs::directory_iterator it{kRaplDir, ec};
	if (ec) {
		return {};
	}

	std::optional<Zone> fallback     = {};
	const fs::directory_iterator end = {};

	while (it != end) {
		if (ec) {
			break;
		}

		const std::string name = it->path().filename().string();

		if (name.starts_with(kZonePrefix) &&
		    name.find(':', kZonePrefix.size()) == std::string::npos) {

			if (auto zone_name = read_line(it->path() / "name")) {

				if (*zone_name == "psys") {
					return Zone{.path = it->path(),
					            .name = std::move(*zone_name)};
				}

				if (!fallback && zone_name->starts_with("package")) {
					fallback = Zone{.path = it->path(),
					                .name = std::move(*zone_name)};
				}
			}
		}
		it.increment(ec);
	}
	return fallback;
}

struct Sample {
	std::int64_t energy_uj                   = {};
	std::chrono::steady_clock::time_point at = {};
};

[[nodiscard]] std::expected<Sample, std::string_view> take_sample(const Zone& zone)
{
	auto energy = read_i64(zone.path / "energy_uj");
	if (!energy) {
		return std::unexpected("permission denied or missing energy_uj");
	}
	return Sample{.energy_uj = *energy, .at = std::chrono::steady_clock::now()};
}

[[nodiscard]] std::expected<double, std::string_view> measure_watts(const Zone& zone)
{
	const auto max_range = read_i64(zone.path / "max_energy_range_uj").value_or(0);

	auto s1 = take_sample(zone);
	if (!s1) {
		return std::unexpected(s1.error());
	}

	usleep(static_cast<useconds_t>(kSampleInterval.count()));

	auto s2 = take_sample(zone);
	if (!s2) {
		return std::unexpected(s2.error());
	}

	const auto delta_uj = unwrap_delta(s2->energy_uj - s1->energy_uj, max_range);
	const std::chrono::duration<double> dt = s2->at - s1->at;
	if (dt.count() <= 0) {
		return std::unexpected("invalid sample interval");
	}

	return microjoules_to_watts(delta_uj, dt);
}

} // namespace rapl

int main()
{
	const auto zone = rapl::find_best_zone();
	if (!zone) {
		std::fputs("no readable RAPL zone found (check permissions / udev rule)\n",
		           stderr);
		return 1;
	}

	const auto watts = rapl::measure_watts(*zone);
	if (!watts) {
		std::fprintf(stderr,
		             "%s: %s\n",
		             zone->path.c_str(),
		             std::string{watts.error()}.c_str());
		return 1;
	}

	char buf[16]   = {};
	auto [ptr, ec] = std::to_chars(
	        buf, buf + sizeof(buf), *watts, std::chars_format::fixed, 2);
	*ptr = '\0';
	std::fputs(buf, stdout);
	std::fputs(" W\n", stdout);
	return 0;
}
