#pragma once

#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace level_request
{
inline std::vector<std::string> strings(const nlohmann::ordered_json &request, const char *name)
{
	std::vector<std::string> values;
	const auto found = request.find(name);

	if (found == request.end() || !found->is_array())
		return values;
	for (const auto &value : *found)
		if (value.is_string())
			values.push_back(value.get<std::string>());
	return values;
}

inline std::vector<std::string> hog_paths(const nlohmann::ordered_json &request)
{
	auto hog_paths = strings(request, "hog_paths");

	if (hog_paths.empty()) {
		const std::string hog_path = request.value("hog_path", "");
		if (!hog_path.empty())
			hog_paths.push_back(hog_path);
	}
	return hog_paths;
}
} // namespace level_request
