#ifndef DXX_XL_METADATA_ADDON_SCOPE_H
#define DXX_XL_METADATA_ADDON_SCOPE_H

#include <physfs.h>
#include <cstring>
#include <string>

namespace xl_compat
{
constexpr char metadata_addon_mount[] = "__dxx_metadata_xl_resources__/";

// Only the two installation definitions explicitly staged by the picker may
// come from this mount. A mission member spelling the same prefix is unowned.
inline std::string metadata_addon_path(const std::string &name)
{
	if (name != "d2x.ham" && name != "d2x-xl.hog") return {};
	const auto path = std::string(metadata_addon_mount) + name;
	const char *owner = PHYSFS_getRealDir(path.c_str());
	const char *mount = owner ? PHYSFS_getMountPoint(owner) : nullptr;
	return mount && !std::strcmp(mount, metadata_addon_mount) ? path : std::string{};
}
} // namespace xl_compat

#endif
