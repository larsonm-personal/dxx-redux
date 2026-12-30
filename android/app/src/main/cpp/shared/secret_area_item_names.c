#include "secret_area_item_names.h"

#include "object.h"
#include "powerup.h"

const char *secret_area_powerup_name(void *user, int id)
{
	(void) user;
	// The game headers assign different IDs to the full map and headlight
	switch (id) {
		case POW_EXTRA_LIFE: return "Extra life";
		case POW_ENERGY: return "Energy";
		case POW_SHIELD_BOOST: return "Shield boost";
		case POW_LASER: return "Laser";
		case POW_KEY_BLUE: return "Blue key";
		case POW_KEY_RED: return "Red key";
		case POW_KEY_GOLD: return "Gold key";
		case POW_FULL_MAP: return "Full map";
		case POW_MISSILE_1: return "Concussion missile";
		case POW_MISSILE_4: return "Concussion missile 4-pack";
		case POW_QUAD_FIRE: return "Quad lasers";
		case POW_VULCAN_WEAPON: return "Vulcan cannon";
		case POW_SPREADFIRE_WEAPON: return "Spreadfire cannon";
		case POW_PLASMA_WEAPON: return "Plasma cannon";
		case POW_FUSION_WEAPON: return "Fusion cannon";
		case POW_PROXIMITY_WEAPON: return "Proximity mine";
		case POW_HOMING_AMMO_1: return "Homing missile";
		case POW_HOMING_AMMO_4: return "Homing missile 4-pack";
		case POW_SMARTBOMB_WEAPON: return "Smart missile";
		case POW_MEGA_WEAPON: return "Mega missile";
		case POW_VULCAN_AMMO: return "Vulcan ammo";
		case POW_CLOAK: return "Cloak";
		case POW_TURBO: return "Turbo";
		case POW_INVULNERABILITY: return "Invulnerability";
		case POW_HEADLIGHT: return "Headlight";
		case POW_MEGAWOW: return "Megawow";
#ifdef DXX_BUILD_DESCENT_II
		case POW_GAUSS_WEAPON: return "Gauss cannon";
		case POW_HELIX_WEAPON: return "Helix cannon";
		case POW_PHOENIX_WEAPON: return "Phoenix cannon";
		case POW_OMEGA_WEAPON: return "Omega cannon";
		case POW_SUPER_LASER: return "Super laser";
		case POW_CONVERTER: return "Energy-to-shield converter";
		case POW_AMMO_RACK: return "Ammo rack";
		case POW_AFTERBURNER: return "Afterburner";
		case POW_SMISSILE1_1: return "Flash missile";
		case POW_SMISSILE1_4: return "Flash missile 4-pack";
		case POW_GUIDED_MISSILE_1: return "Guided missile";
		case POW_GUIDED_MISSILE_4: return "Guided missile 4-pack";
		case POW_SMART_MINE: return "Smart mine";
		case POW_MERCURY_MISSILE_1: return "Mercury missile";
		case POW_MERCURY_MISSILE_4: return "Mercury missile 4-pack";
		case POW_EARTHSHAKER_MISSILE: return "Earthshaker missile";
		case POW_FLAG_BLUE: return "Blue flag";
		case POW_FLAG_RED: return "Red flag";
#else
		case POW_RADAR_ROBOTS: return "Robot radar";
		case POW_RADAR_POWERUPS: return "Powerup radar";
#endif
		default: return NULL;
	}
}
