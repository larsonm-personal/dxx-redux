#ifndef DXX_ROUTE_BITMAPS_HPP
#define DXX_ROUTE_BITMAPS_HPP

#ifdef DXX_BUILD_DESCENT_II
#include <string>
extern "C" {
#include "gamepal.h"
#include "physfsx.h"
#include "piggy.h"
#include "strutil.h"
#ifdef DXX_XL_RUNTIME
#include "preview.h"
#endif
}

class RouteBitmaps
{
	std::string previous_palette;
	std::string previous_pig_palette;
	bool prepared_xl = false;

  public:
	RouteBitmaps(const RouteBitmaps &) = delete;
	RouteBitmaps &operator=(const RouteBitmaps &) = delete;
	RouteBitmaps(char *level_file, bool d2_assets)
	{
		char replacement[FILENAME_LEN];
		if (!d2_assets)
			return;
#ifdef DXX_XL_RUNTIME
		prepared_xl = xl_level_extensions_active() != 0;
#endif
		char extension[] = ".POG";
		change_filename_extension(replacement, level_file, extension);
		if (!prepared_xl && !PHYSFSX_exists(replacement, 1))
			return;
		previous_palette = last_palette_loaded;
		previous_pig_palette = last_palette_loaded_pig;
		if (previous_pig_palette.empty())
			previous_pig_palette = "groupa.256";
		// Collision visibility must use the same transparent pixels as gameplay.
		load_palette(Current_level_palette, 1, 1);
		load_bitmap_replacements(level_file);
	}

	~RouteBitmaps()
	{
		if (previous_pig_palette.empty())
			return;
		// The XL owner restores the bitmap headers it replaced before a palette change.
		if (prepared_xl)
			free_bitmap_replacements();
		last_palette_loaded_pig[0] = '\0';
		load_palette(previous_pig_palette.data(), 1, 1);
		if (!prepared_xl)
			free_bitmap_replacements();
		if (!previous_palette.empty())
			load_palette(previous_palette.data(), 0, 1);
	}
};
#endif

#endif
