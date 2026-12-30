#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace save_catalog
{

nlohmann::json resume_options(const char *files_dir);
nlohmann::json list_slots(const char *files_dir);
nlohmann::json delete_slot(const char *files_dir, const char *path,
                           int64_t expected_timestamp, int expected_slot);

} // namespace save_catalog
