#ifndef DXX_WEAPON_DAMAGE_PARENT_H
#define DXX_WEAPON_DAMAGE_PARENT_H

#include "object.h"
#include "player.h"
#include "robot.h"

/* A projectile can outlive its owner, and the slot can already be in use again */
static inline object *weapon_damage_parent(const object *weapon)
{
	const int index = weapon->ctype.laser_info.parent_num;
	if (index < 0 || index > Highest_object_index) return NULL;
	object *parent = &Objects[index];
	if (parent->type == OBJ_NONE || parent->signature != weapon->ctype.laser_info.parent_signature) return NULL;
	const int type = weapon->ctype.laser_info.parent_type;
	if (type != parent->type && !(type == OBJ_PLAYER && parent->type == OBJ_GHOST)) return NULL;
	if ((type == OBJ_PLAYER || type == OBJ_GHOST) && parent->id >= MAX_PLAYERS) return NULL;
	if (type == OBJ_ROBOT && parent->id >= MAX_ROBOT_TYPES) return NULL;
	return parent;
}

#endif
