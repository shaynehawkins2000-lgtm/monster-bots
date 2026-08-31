#include "../include/purge_bot.h"
#include "g_local.h"
#include "purge_game.h"
#include "purge_q2.h"

#include <stdlib.h>
#include <string.h>

#define PURGE_Q2_MAX_WEAPONS 16
#define PURGE_Q2_MOVE_SCALE 400.0f

void ClientThink(edict_t *ent, usercmd_t *ucmd);

typedef struct purge_q2_state_s {
    pb_bot_t *brain;
    unsigned int navigation_revision;
    pb_entity_t *entities;
    size_t entity_capacity;
    pb_weapon_t weapons[PURGE_Q2_MAX_WEAPONS];
    edict_t *self;
} purge_q2_state_t;

static pb_vec3_t PurgeQ2_Vector(const vec3_t value)
{
    pb_vec3_t result;
    result.x = value[0];
    result.y = value[1];
    result.z = value[2];
    return result;
}

static void PurgeQ2_CopyVector(pb_vec3_t value, vec3_t result)
{
    result[0] = value.x;
    result[1] = value.y;
    result[2] = value.z;
}

static uint32_t PurgeQ2_EntityId(const edict_t *entity)
{
    if (!entity || entity < g_edicts || entity >= g_edicts + globals.num_edicts)
        return PB_INVALID_ID;
    return (uint32_t)(entity - g_edicts);
}

static pb_relationship_t PurgeQ2_Relationship(const edict_t *self,
                                               const edict_t *other)
{
    if (!other || other == self) return PB_RELATION_FRIENDLY;
    if (ctf->value && self->client && other->client &&
        self->client->resp.ctf_team != CTF_NOTEAM &&
        self->client->resp.ctf_team == other->client->resp.ctf_team)
        return PB_RELATION_FRIENDLY;
    if (self->client && other->client && self->client->pers.team_no > 0 &&
        self->client->pers.team_no == other->client->pers.team_no)
        return PB_RELATION_FRIENDLY;
    return PB_RELATION_HOSTILE;
}

static pb_trace_result_t PurgeQ2_Trace(void *user, pb_vec3_t start_value,
                                      pb_vec3_t end_value, float radius,
                                      float height, uint32_t contents_mask)
{
    purge_q2_state_t *state = (purge_q2_state_t *)user;
    pb_trace_result_t result;
    trace_t trace;
    vec3_t start, end, mins, maxs;
    int mask;

    PurgeQ2_CopyVector(start_value, start);
    PurgeQ2_CopyVector(end_value, end);
    VectorClear(mins);
    VectorClear(maxs);
    if (radius > 0.0f || height > 0.0f) {
        VectorSet(mins, -radius, -radius, -24.0f);
        VectorSet(maxs, radius, radius, height > 24.0f ? height - 24.0f : height);
        mask = MASK_PLAYERSOLID;
    } else {
        mask = MASK_SHOT;
    }
    if (contents_mask & PB_CONTENTS_HAZARD)
        mask |= CONTENTS_LAVA | CONTENTS_SLIME;

    trace = gi.trace(start, mins, maxs, end, state->self, mask);
    memset(&result, 0, sizeof(result));
    result.fraction = trace.fraction;
    result.end_position = PurgeQ2_Vector(trace.endpos);
    result.hit_entity_id = PurgeQ2_EntityId(trace.ent);
    result.starts_solid = trace.startsolid || trace.allsolid;
    if (trace.contents & (CONTENTS_SOLID | CONTENTS_WINDOW))
        result.contents |= PB_CONTENTS_SOLID;
    if (trace.contents & (CONTENTS_LAVA | CONTENTS_SLIME))
        result.contents |= PB_CONTENTS_HAZARD;
    if (trace.contents & CONTENTS_WATER)
        result.contents |= PB_CONTENTS_WATER;
    return result;
}

static int PurgeQ2_NameIs(const gitem_t *item, const char *name)
{
    return item && item->pickup_name &&
           Q_stricmp(item->pickup_name, (char *)name) == 0;
}

static void PurgeQ2_WeaponProfile(const gitem_t *item, pb_weapon_t *weapon)
{
    weapon->style = PB_WEAPON_HITSCAN;
    weapon->ideal_range = 450.0f;
    weapon->maximum_range = 1200.0f;
    weapon->refire_seconds = 0.5f;
    weapon->utility = 50.0f;

    if (PurgeQ2_NameIs(item, "Blaster")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->projectile_speed = 1000.0f;
        weapon->ideal_range = 420.0f;
        weapon->utility = 32.0f;
    } else if (PurgeQ2_NameIs(item, "Shotgun")) {
        weapon->ideal_range = 280.0f;
        weapon->maximum_range = 850.0f;
        weapon->utility = 58.0f;
    } else if (PurgeQ2_NameIs(item, "Super Shotgun")) {
        weapon->ideal_range = 190.0f;
        weapon->maximum_range = 650.0f;
        weapon->utility = 72.0f;
    } else if (PurgeQ2_NameIs(item, "Machinegun")) {
        weapon->flags = PB_WEAPON_AUTOMATIC;
        weapon->ideal_range = 520.0f;
        weapon->maximum_range = 1400.0f;
        weapon->refire_seconds = 0.1f;
        weapon->utility = 64.0f;
    } else if (PurgeQ2_NameIs(item, "Chaingun")) {
        weapon->flags = PB_WEAPON_AUTOMATIC;
        weapon->ideal_range = 520.0f;
        weapon->maximum_range = 1500.0f;
        weapon->refire_seconds = 0.1f;
        weapon->utility = 84.0f;
    } else if (PurgeQ2_NameIs(item, "Grenade Launcher") ||
               PurgeQ2_NameIs(item, "Grenades")) {
        weapon->style = PB_WEAPON_LOBBED;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->projectile_speed = 600.0f;
        weapon->minimum_range = 170.0f;
        weapon->ideal_range = 430.0f;
        weapon->maximum_range = 900.0f;
        weapon->splash_radius = 120.0f;
        weapon->refire_seconds = 1.0f;
        weapon->utility = 71.0f;
    } else if (PurgeQ2_NameIs(item, "Rocket Launcher")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->projectile_speed = 650.0f;
        weapon->minimum_range = 145.0f;
        weapon->ideal_range = 520.0f;
        weapon->maximum_range = 1300.0f;
        weapon->splash_radius = 120.0f;
        weapon->refire_seconds = 0.8f;
        weapon->utility = 88.0f;
    } else if (PurgeQ2_NameIs(item, "HyperBlaster")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->flags = PB_WEAPON_AUTOMATIC;
        weapon->projectile_speed = 1000.0f;
        weapon->ideal_range = 560.0f;
        weapon->maximum_range = 1500.0f;
        weapon->refire_seconds = 0.1f;
        weapon->utility = 82.0f;
    } else if (PurgeQ2_NameIs(item, "Railgun")) {
        weapon->ideal_range = 900.0f;
        weapon->maximum_range = 3000.0f;
        weapon->refire_seconds = 1.5f;
        weapon->utility = 96.0f;
    } else if (PurgeQ2_NameIs(item, "BFG10K")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->projectile_speed = 400.0f;
        weapon->minimum_range = 320.0f;
        weapon->ideal_range = 760.0f;
        weapon->maximum_range = 1800.0f;
        weapon->splash_radius = 220.0f;
        weapon->refire_seconds = 1.0f;
        weapon->utility = 112.0f;
    } else if (PurgeQ2_NameIs(item, "Grapple")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->projectile_speed = 650.0f;
        weapon->ideal_range = 350.0f;
        weapon->maximum_range = 900.0f;
        weapon->utility = 22.0f;
    }
}

static size_t PurgeQ2_BuildWeapons(edict_t *self, purge_q2_state_t *state)
{
    int index;
    size_t count = 0;
    for (index = 1; index < game.num_items && count < PURGE_Q2_MAX_WEAPONS; ++index) {
        gitem_t *item = &itemlist[index];
        pb_weapon_t *weapon;
        gitem_t *ammo;
        if (!(item->flags & IT_WEAPON) || !item->weaponthink ||
            self->client->pers.inventory[index] <= 0) continue;
        weapon = &state->weapons[count++];
        memset(weapon, 0, sizeof(*weapon));
        weapon->id = (uint32_t)index;
        if (item->ammo) {
            ammo = FindItem(item->ammo);
            weapon->ammo = ammo ? self->client->pers.inventory[ITEM_INDEX(ammo)] : 0;
            weapon->ammo_per_shot = item->quantity > 0 ? item->quantity : 1;
        } else {
            weapon->ammo = -1;
            weapon->ammo_per_shot = 0;
        }
        PurgeQ2_WeaponProfile(item, weapon);
    }
    return count;
}

static pb_item_kind_t PurgeQ2_ItemKind(const edict_t *entity)
{
    const gitem_t *item = entity->item;
    if (!item) return PB_ITEM_NONE;
    if (entity->classname && strstr(entity->classname, "item_flag_") == entity->classname)
        return PB_ITEM_OBJECTIVE;
    if (entity->classname && strstr(entity->classname, "item_health") == entity->classname)
        return PB_ITEM_HEALTH;
    if (item->flags & IT_ARMOR) return PB_ITEM_ARMOR;
    if (item->flags & IT_POWERUP) return PB_ITEM_POWERUP;
    if (item->flags & IT_TECH) return PB_ITEM_POWERUP;
    if (item->flags & IT_WEAPON) return PB_ITEM_WEAPON;
    if (item->flags & IT_AMMO) return PB_ITEM_AMMO;
    return PB_ITEM_NONE;
}

static int PurgeQ2_IsProjectile(const edict_t *entity)
{
    const char *name = entity->classname;
    if (!name) return 0;
    return Q_stricmp((char *)name, "rocket") == 0 ||
           Q_stricmp((char *)name, "grenade") == 0 ||
           Q_stricmp((char *)name, "hgrenade") == 0 ||
           Q_stricmp((char *)name, "bfg blast") == 0;
}

static size_t PurgeQ2_BuildEntities(edict_t *self, purge_q2_state_t *state)
{
    edict_t *entity;
    size_t count = 0;
    int index;
    for (index = 1; index < globals.num_edicts && count < state->entity_capacity; ++index) {
        pb_entity_t *output;
        pb_item_kind_t item_kind;
        entity = &g_edicts[index];
        if (!entity->inuse || entity == self || (entity->svflags & SVF_NOCLIENT)) continue;
        output = &state->entities[count];
        memset(output, 0, sizeof(*output));
        output->id = (uint32_t)index;
        output->position = PurgeQ2_Vector(entity->s.origin);
        output->velocity = PurgeQ2_Vector(entity->velocity);
        output->radius = 16.0f;
        output->height = entity->maxs[2] - entity->mins[2];

        if (entity->client) {
            output->kind = PB_ENTITY_ACTOR;
            output->relationship = PurgeQ2_Relationship(self, entity);
            output->health = (float)entity->health;
            output->maximum_health = (float)entity->max_health;
            if (entity->health > 0 && entity->deadflag == DEAD_NO)
                output->flags |= PB_ENTITY_ALIVE;
            if (entity->groundentity) output->flags |= PB_ENTITY_GROUNDED;
            if (entity->client->invincible_framenum > level.framenum)
                output->flags |= PB_ENTITY_INVULNERABLE;
            if (entity->client->quad_framenum > level.framenum)
                output->flags |= PB_ENTITY_DANGEROUS;
            ++count;
            continue;
        }

        item_kind = PurgeQ2_ItemKind(entity);
        if (entity->item && item_kind != PB_ITEM_NONE && entity->solid != SOLID_NOT) {
            output->kind = PB_ENTITY_ITEM;
            output->relationship = PB_RELATION_NEUTRAL;
            output->item_kind = item_kind;
            output->value = entity->count > 0 ? (float)entity->count :
                            entity->item->quantity > 0 ? (float)entity->item->quantity : 20.0f;
            ++count;
            continue;
        }

        if (PurgeQ2_IsProjectile(entity)) {
            output->kind = PB_ENTITY_PROJECTILE;
            output->relationship = PurgeQ2_Relationship(self, entity->owner);
            output->flags = PB_ENTITY_DANGEROUS;
            output->danger_radius = 320.0f;
            ++count;
        }
    }
    return count;
}

static uint32_t PurgeQ2_Powerups(const edict_t *self)
{
    uint32_t result = 0;
    gitem_t *item;
    item = FindItem("Quad Damage");
    if (item && self->client->pers.inventory[ITEM_INDEX(item)] > 0)
        result |= PB_POWERUP_OFFENSE;
    item = FindItem("Invulnerability");
    if (item && self->client->pers.inventory[ITEM_INDEX(item)] > 0)
        result |= PB_POWERUP_DEFENSE;
    item = FindItem("Rebreather");
    if (item && self->client->pers.inventory[ITEM_INDEX(item)] > 0)
        result |= PB_POWERUP_BREATHING;
    item = FindItem("Environment Suit");
    if (item && self->client->pers.inventory[ITEM_INDEX(item)] > 0)
        result |= PB_POWERUP_HAZARD;
    return result;
}

static void PurgeQ2_UsePowerup(edict_t *self, uint32_t powerup)
{
    gitem_t *item = NULL;
    if (powerup == PB_POWERUP_OFFENSE) item = FindItem("Quad Damage");
    else if (powerup == PB_POWERUP_DEFENSE) item = FindItem("Invulnerability");
    else if (powerup == PB_POWERUP_BREATHING) item = FindItem("Rebreather");
    else if (powerup == PB_POWERUP_HAZARD) item = FindItem("Environment Suit");
    if (item && item->use && self->client->pers.inventory[ITEM_INDEX(item)] > 0)
        item->use(self, item);
}

static purge_q2_state_t *PurgeQ2_Create(edict_t *self)
{
    purge_q2_state_t *state;
    pb_config_t config;
    size_t capacity;
    if (!self || !self->bot_info || !self->bot_pers) return NULL;
    if (self->bot_info->purge_state)
        return (purge_q2_state_t *)self->bot_info->purge_state;
    state = (purge_q2_state_t *)calloc(1, sizeof(*state));
    if (!state) return NULL;
    capacity = game.maxentities > 0 ? (size_t)game.maxentities : 1024u;
    state->entities = (pb_entity_t *)calloc(capacity, sizeof(*state->entities));
    if (!state->entities) {
        free(state);
        return NULL;
    }
    config = pb_default_config();
    config.skill = self->bot_pers->skill;
    config.seed = (uint32_t)(self->bot_pers->playernum + 1) * UINT32_C(2654435761);
    config.maximum_nav_nodes = 2048;
    config.maximum_nav_links = MAX_NODE_LINKS;
    config.movement_speed = self->bot_pers->speed;
    state->brain = pb_bot_create(&config);
    if (!state->brain) {
        free(state->entities);
        free(state);
        return NULL;
    }
    state->entity_capacity = capacity;
    state->self = self;
    self->bot_info->purge_state = state;
    PurgeGame_LoadBrainNavigation(state->brain);
    state->navigation_revision = PurgeGame_NavigationRevision();
    return state;
}

void PurgeQ2_Destroy(edict_t *self)
{
    purge_q2_state_t *state;
    if (!self || !self->bot_info || !self->bot_info->purge_state) return;
    state = (purge_q2_state_t *)self->bot_info->purge_state;
    pb_bot_destroy(state->brain);
    free(state->entities);
    free(state);
    self->bot_info->purge_state = NULL;
}

static void PurgeQ2_SelectWeapon(edict_t *self, uint32_t id)
{
    gitem_t *item;
    if (id == PB_INVALID_ID || id >= (uint32_t)game.num_items) return;
    item = &itemlist[id];
    if ((item->flags & IT_WEAPON) && item->use &&
        self->client->pers.inventory[id] > 0)
        item->use(self, item);
}

/*
 * Bots use normal Quake II player entities, so their third-person weapon is
 * encoded in modelindex2 and the high byte of skinnum.  Keep that protocol
 * state synchronized and recover to the always-owned Blaster if a spawn or
 * mod interaction leaves the active weapon invalid.
 */
static void PurgeQ2_EnsureWeaponState(edict_t *self)
{
    gitem_t *weapon;
    int weapon_index;
    int player_index;

    if (!self || !self->client || self->health < 1 ||
        self->deadflag != DEAD_NO) return;

    weapon = self->client->pers.weapon;
    weapon_index = weapon ? ITEM_INDEX(weapon) : -1;
    if (!weapon || weapon_index <= 0 || weapon_index >= game.num_items ||
        !(weapon->flags & IT_WEAPON) || !weapon->weaponthink ||
        self->client->pers.inventory[weapon_index] <= 0) {
        weapon = FindItem("Blaster");
        if (!weapon) return;
        weapon_index = ITEM_INDEX(weapon);
        self->client->pers.inventory[weapon_index] = 1;
        self->client->newweapon = weapon;
        ChangeWeapon(self);
    }

    if (self->s.modelindex != 255) return;
    player_index = (int)(self - g_edicts) - 1;
    self->s.modelindex2 = 255;
    self->s.skinnum = player_index | ((weapon->weapmodel & 0xff) << 8);
    if (!self->client->ps.gunindex && weapon->view_model)
        self->client->ps.gunindex = gi.modelindex(weapon->view_model);
}

static void PurgeQ2_ApplyCommand(edict_t *self, const pb_command_t *command)
{
    usercmd_t usercmd;
    edict_t *focus;
    memset(&usercmd, 0, sizeof(usercmd));
    PurgeQ2_SelectWeapon(self, command->selected_weapon_id);
    if (command->actions & PB_ACTION_USE_POWERUP)
        PurgeQ2_UsePowerup(self, command->use_powerup);
    if (command->focus_entity_id != PB_INVALID_ID &&
        command->focus_entity_id < (uint32_t)globals.num_edicts) {
        focus = &g_edicts[command->focus_entity_id];
        self->enemy = focus->inuse ? focus : NULL;
    } else {
        self->enemy = NULL;
    }

    usercmd.angles[PITCH] = (short)(ANGLE2SHORT(command->look_pitch) -
                                    self->client->ps.pmove.delta_angles[PITCH]);
    usercmd.angles[YAW] = (short)(ANGLE2SHORT(command->look_yaw) -
                                  self->client->ps.pmove.delta_angles[YAW]);
    usercmd.angles[ROLL] = (short)(-self->client->ps.pmove.delta_angles[ROLL]);
    usercmd.forwardmove = (short)(command->forward_move * PURGE_Q2_MOVE_SCALE);
    usercmd.sidemove = (short)(command->side_move * PURGE_Q2_MOVE_SCALE);
    usercmd.upmove = (short)(command->up_move * PURGE_Q2_MOVE_SCALE);
    if (command->actions & PB_ACTION_JUMP) usercmd.upmove = 400;
    if (command->actions & PB_ACTION_CROUCH) usercmd.upmove = -400;
    if (command->actions & PB_ACTION_ATTACK) usercmd.buttons |= BUTTON_ATTACK;
    usercmd.msec = (byte)(FRAMETIME * 1000.0f);
    usercmd.lightlevel = (byte)self->light_level;
    ClientThink(self, &usercmd);
    ClientBeginServerFrame(self);
}

void PurgeQ2_RunFrame(edict_t *self)
{
    purge_q2_state_t *state;
    pb_self_t self_state;
    pb_world_t snapshot;
    pb_command_t command;
    gitem_t *active;
    int armor_index, contents;

    if (!self || !self->inuse || !self->client || self->deadflag != DEAD_NO) return;
    PurgeQ2_EnsureWeaponState(self);
    state = PurgeQ2_Create(self);
    if (!state) return;
    if (state->navigation_revision != PurgeGame_NavigationRevision()) {
        PurgeGame_LoadBrainNavigation(state->brain);
        state->navigation_revision = PurgeGame_NavigationRevision();
    }
    state->self = self;
    memset(&self_state, 0, sizeof(self_state));
    self_state.id = PurgeQ2_EntityId(self);
    self_state.position = PurgeQ2_Vector(self->s.origin);
    self_state.velocity = PurgeQ2_Vector(self->velocity);
    self_state.last_damage_origin = PurgeQ2_Vector(self->client->damage_from);
    self_state.view_yaw = self->client->ps.viewangles[YAW];
    self_state.view_pitch = self->client->ps.viewangles[PITCH];
    self_state.radius = 16.0f;
    self_state.standing_height = 56.0f;
    self_state.crouching_height = 32.0f;
    self_state.eye_height = (float)self->viewheight;
    self_state.health = (float)self->health;
    self_state.maximum_health = (float)self->max_health;
    armor_index = ArmorIndex(self);
    self_state.armor = armor_index ? (float)self->client->pers.inventory[armor_index] : 0.0f;
    self_state.air_remaining = self->air_finished - level.time;
    self_state.grounded = self->groundentity != NULL;
    self_state.submerged = self->waterlevel >= 2;
    contents = gi.pointcontents(self->s.origin);
    self_state.in_hazard = (contents & (CONTENTS_LAVA | CONTENTS_SLIME)) != 0;
    self_state.was_damaged = self->client->damage_blood > 0 ||
                             self->client->damage_armor > 0;
    self_state.usable_powerups = PurgeQ2_Powerups(self);
    self_state.weapon_count = PurgeQ2_BuildWeapons(self, state);
    self_state.weapons = state->weapons;
    active = self->client->pers.weapon;
    self_state.active_weapon_id = active ? (uint32_t)ITEM_INDEX(active) : PB_INVALID_ID;
    self_state.weapon_busy = self->client->weaponstate == WEAPON_ACTIVATING ||
                             self->client->weaponstate == WEAPON_DROPPING;

    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.time_seconds = level.time;
    snapshot.delta_seconds = FRAMETIME;
    snapshot.entity_count = PurgeQ2_BuildEntities(self, state);
    snapshot.entities = state->entities;
    snapshot.trace = PurgeQ2_Trace;
    snapshot.trace_user = state;
    if (pb_bot_update(state->brain, &snapshot, &self_state, &command))
        PurgeQ2_ApplyCommand(self, &command);
    self->nextthink = level.time + FRAMETIME;
}

void PurgeQ2_Think(edict_t *self)
{
    PurgeQ2_RunFrame(self);
}
