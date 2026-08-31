#include "../include/purge_bot.h"
#include "g_local.h"
#include "purge_monster.h"
#include <float.h>

#define PURGE_MONSTER_ENTITY_CAPACITY 256
#define PURGE_MONSTER_WEAPON_ID 1

typedef enum purge_monster_control_e {
    PURGE_CONTROL_DIRECT = 0,
    PURGE_CONTROL_NATIVE_COMBAT
} purge_monster_control_t;

typedef struct purge_monster_profile_s {
    purge_monster_control_t control;
    float melee_range;
    float movement_speed;
    const char *description;
} purge_monster_profile_t;

typedef struct purge_monster_state_s {
    edict_t *entity;
    pb_bot_t *brain;
    pb_entity_t entities[PURGE_MONSTER_ENTITY_CAPACITY];
    pb_weapon_t weapon;
    pb_command_t command;
    purge_monster_profile_t profile;
    uint32_t target_id;
    float previous_health;
    float next_attack_time;
    float next_hunt_time;
    float next_jump_time;
    float steering_yaw;
    float steering_until;
    float wander_yaw;
    float next_wander_turn;
    uint32_t wander_seed;
    int steering_side;
    int wandering;
    int command_valid;
    struct purge_monster_state_s *next;
} purge_monster_state_t;

static purge_monster_state_t *purge_monster_states;
static cvar_t *purge_monsters;
static cvar_t *purge_monster_skill;
static cvar_t *purge_monster_debug;
static cvar_t *purge_monster_strafe;
static cvar_t *purge_monster_hunt;
static cvar_t *purge_monster_wander;
static cvar_t *purge_monster_jump;
static cvar_t *purge_monster_jump_speed;
static float purge_monster_next_global_jump;

static pb_vec3_t PurgeMonster_Vector(const vec3_t value)
{
    pb_vec3_t result;
    result.x = value[0];
    result.y = value[1];
    result.z = value[2];
    return result;
}

static void PurgeMonster_CopyVector(pb_vec3_t value, vec3_t result)
{
    result[0] = value.x;
    result[1] = value.y;
    result[2] = value.z;
}

static uint32_t PurgeMonster_EntityId(const edict_t *entity)
{
    if (!entity || entity < g_edicts || entity >= g_edicts + globals.num_edicts)
        return PB_INVALID_ID;
    return (uint32_t)(entity - g_edicts);
}

static int PurgeMonster_IsProjectile(const edict_t *entity)
{
    const char *name = entity ? entity->classname : NULL;
    if (!name)
        return false;
    return Q_stricmp((char *)name, "rocket") == 0 ||
           Q_stricmp((char *)name, "grenade") == 0 ||
           Q_stricmp((char *)name, "hgrenade") == 0 ||
           Q_stricmp((char *)name, "bfg blast") == 0 ||
           Q_stricmp((char *)name, "bolt") == 0;
}

static pb_trace_result_t PurgeMonster_Trace(void *user, pb_vec3_t start_value,
                                            pb_vec3_t end_value, float radius,
                                            float height, uint32_t contents_mask)
{
    purge_monster_state_t *state = (purge_monster_state_t *)user;
    pb_trace_result_t result;
    trace_t trace;
    vec3_t start, end, mins, maxs;
    float bottom;
    int mask;

    PurgeMonster_CopyVector(start_value, start);
    PurgeMonster_CopyVector(end_value, end);
    VectorClear(mins);
    VectorClear(maxs);
    if (radius > 0.0f || height > 0.0f) {
        bottom = state && state->entity ? state->entity->mins[2] : -24.0f;
        VectorSet(mins, -radius, -radius, bottom);
        VectorSet(maxs, radius, radius, bottom + height);
        mask = MASK_MONSTERSOLID;
    } else {
        mask = MASK_SHOT;
    }
    if (contents_mask & PB_CONTENTS_HAZARD)
        mask |= CONTENTS_LAVA | CONTENTS_SLIME;

    trace = gi.trace(start, mins, maxs, end,
                     state ? state->entity : NULL, mask);
    memset(&result, 0, sizeof(result));
    result.fraction = trace.fraction;
    result.end_position = PurgeMonster_Vector(trace.endpos);
    result.hit_entity_id = PurgeMonster_EntityId(trace.ent);
    result.starts_solid = trace.startsolid || trace.allsolid;
    if (trace.contents & (CONTENTS_SOLID | CONTENTS_WINDOW))
        result.contents |= PB_CONTENTS_SOLID;
    if (trace.contents & (CONTENTS_LAVA | CONTENTS_SLIME))
        result.contents |= PB_CONTENTS_HAZARD;
    if (trace.contents & CONTENTS_WATER)
        result.contents |= PB_CONTENTS_WATER;
    return result;
}

static int PurgeMonster_EffectiveSkill(void)
{
    int value;
    if (purge_monster_skill && purge_monster_skill->value >= 1.0f)
        value = (int)purge_monster_skill->value;
    else
        value = 3 + (int)skill->value * 2;
    if (value < 1)
        value = 1;
    if (value > 10)
        value = 10;
    return value;
}

static float PurgeMonster_Clampf(float value, float minimum, float maximum)
{
    if (value < minimum)
        return minimum;
    if (value > maximum)
        return maximum;
    return value;
}

static float PurgeMonster_Random(purge_monster_state_t *state)
{
    uint32_t value;

    value = state->wander_seed;
    if (!value)
        value = UINT32_C(0x9e3779b9);
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    state->wander_seed = value;
    return (float)(value & UINT32_C(0x00ffffff)) / 16777216.0f;
}

static qboolean PurgeMonster_NameIs(const edict_t *self, const char *name)
{
    return self && self->classname &&
           Q_stricmp((char *)self->classname, (char *)name) == 0;
}

static qboolean PurgeMonster_IsScriptedNoncombatant(const edict_t *self)
{
    if (!self)
        return true;
    if (self->monsterinfo.aiflags & AI_GOOD_GUY)
        return true;
    return PurgeMonster_NameIs(self, "misc_actor") ||
           PurgeMonster_NameIs(self, "misc_insane") ||
           PurgeMonster_NameIs(self, "monster_commander_body") ||
           PurgeMonster_NameIs(self, "monster_boss3_stand");
}

static purge_monster_profile_t PurgeMonster_Profile(edict_t *self)
{
    purge_monster_profile_t profile;

    profile.control = PURGE_CONTROL_DIRECT;
    profile.melee_range = MELEE_DISTANCE + 18.0f;
    profile.movement_speed = 190.0f;
    profile.description = "ranged";

    /* These monsters use checkattack for behavior that is more complicated
       than choosing a weapon animation. Keep their resurrection, leap, and
       boss attack state machines intact while Purge supplies hostile targets. */
    if (PurgeMonster_NameIs(self, "monster_medic")) {
        profile.control = PURGE_CONTROL_NATIVE_COMBAT;
        profile.movement_speed = 180.0f;
        profile.description = "native medic/support";
    } else if (PurgeMonster_NameIs(self, "monster_mutant")) {
        profile.control = PURGE_CONTROL_NATIVE_COMBAT;
        profile.melee_range = MELEE_DISTANCE + 24.0f;
        profile.movement_speed = 210.0f;
        profile.description = "native melee/leap";
    } else if (PurgeMonster_NameIs(self, "monster_boss2") ||
               PurgeMonster_NameIs(self, "monster_jorg") ||
               PurgeMonster_NameIs(self, "monster_makron")) {
        profile.control = PURGE_CONTROL_NATIVE_COMBAT;
        profile.movement_speed = 105.0f;
        profile.description = "native boss";
    } else if (PurgeMonster_NameIs(self, "monster_berserk") ||
               PurgeMonster_NameIs(self, "monster_brain") ||
               PurgeMonster_NameIs(self, "monster_flipper")) {
        profile.melee_range = MELEE_DISTANCE + 24.0f;
        profile.movement_speed = PurgeMonster_NameIs(self, "monster_flipper") ?
                                 220.0f : 205.0f;
        profile.description = PurgeMonster_NameIs(self, "monster_flipper") ?
                              "swimming melee" : "ground melee";
    } else if (PurgeMonster_NameIs(self, "monster_parasite")) {
        profile.melee_range = 0.0f;
        profile.movement_speed = 185.0f;
        profile.description = "short-range drain";
    } else if (PurgeMonster_NameIs(self, "monster_flyer") ||
               PurgeMonster_NameIs(self, "monster_floater")) {
        profile.melee_range = MELEE_DISTANCE + 26.0f;
        profile.movement_speed = 215.0f;
        profile.description = "flying hybrid";
    } else if (PurgeMonster_NameIs(self, "monster_hover")) {
        profile.melee_range = 0.0f;
        profile.movement_speed = 205.0f;
        profile.description = "flying ranged";
    } else if (PurgeMonster_NameIs(self, "monster_gladiator") ||
               PurgeMonster_NameIs(self, "monster_chick")) {
        profile.melee_range = MELEE_DISTANCE + 24.0f;
        profile.movement_speed = 180.0f;
        profile.description = "ground hybrid";
    } else if (PurgeMonster_NameIs(self, "monster_tank") ||
               PurgeMonster_NameIs(self, "monster_tank_commander") ||
               PurgeMonster_NameIs(self, "monster_supertank")) {
        profile.movement_speed = 110.0f;
        profile.description = "heavy ranged";
    }
    return profile;
}

static float PurgeMonster_WalkFraction(edict_t *self, float yaw,
                                       float distance)
{
    vec3_t end;
    trace_t trace;
    float radians = yaw * M_PI / 180.0f;

    VectorCopy(self->s.origin, end);
    end[0] += cos(radians) * distance;
    end[1] += sin(radians) * distance;
    trace = gi.trace(self->s.origin, self->mins, self->maxs, end, self,
                     MASK_MONSTERSOLID);
    if (trace.startsolid || trace.allsolid)
        return 0.0f;
    return trace.fraction;
}

static qboolean PurgeMonster_CanStartAttack(edict_t *self)
{
    mmove_t *move;
    mframe_t *frame;
    int index;

    if (!self || !self->monsterinfo.currentmove)
        return false;
    move = self->monsterinfo.currentmove;
    if (self->s.frame < move->firstframe || self->s.frame > move->lastframe)
        return false;
    index = self->s.frame - move->firstframe;
    frame = &move->frame[index];
    return frame->aifunc == ai_run || frame->aifunc == ai_walk ||
           frame->aifunc == ai_stand;
}

static qboolean PurgeMonster_ValidPlayer(edict_t *entity)
{
    return entity && entity->inuse && entity->client && entity->health > 0 &&
           !(entity->flags & FL_NOTARGET);
}

static void PurgeMonster_StartHunt(edict_t *self,
                                   purge_monster_state_t *state)
{
    edict_t *target = NULL;
    float best_distance = FLT_MAX;
    int index;

    if (!self || !state || !purge_monster_hunt ||
        purge_monster_hunt->value <= 0.0f ||
        level.time < state->next_hunt_time ||
        (self->svflags & SVF_NOCLIENT) ||
        (self->monsterinfo.aiflags & (AI_STAND_GROUND | AI_COMBAT_POINT)) ||
        self->movetarget)
        return;

    /* Native sound pursuit temporarily uses a player_noise entity as enemy.
       Never discard a live sound goal: ai_run's AI_SOUND_TARGET path expects
       that pointer to remain valid until it reaches or abandons the noise. */
    if ((self->monsterinfo.aiflags & AI_SOUND_TARGET) && self->enemy &&
        self->enemy->inuse)
        return;
    if (self->monsterinfo.aiflags & AI_SOUND_TARGET)
        self->monsterinfo.aiflags &= ~AI_SOUND_TARGET;
    if (self->enemy && self->enemy->inuse && self->enemy->health > 0)
        return;
    self->enemy = NULL;
    for (index = 1; index <= game.maxclients; ++index) {
        edict_t *candidate = &g_edicts[index];
        vec3_t delta;
        float distance;
        if (!PurgeMonster_ValidPlayer(candidate))
            continue;
        VectorSubtract(candidate->s.origin, self->s.origin, delta);
        distance = VectorLength(delta);
        if (distance < best_distance) {
            best_distance = distance;
            target = candidate;
        }
    }

    state->next_hunt_time = level.time + 1.0f;
    if (!target) {
        /* A previous run animation may still execute once after its enemy is
           removed (death, disconnect, or level transition). Put it in a safe
           idle move instead of allowing native ai_run to see a null enemy. */
        if (self->monsterinfo.stand)
            self->monsterinfo.stand(self);
        return;
    }

    /* Purge's generic core deliberately acquires only visible enemies. A
       deathmatch bot would normally have a navigation graph for roaming, but
       these BSPs do not provide one. Give the monster a hunt objective and
       let Quake II's native lost-sight/player-trail code navigate the map
       until Purge obtains line of sight and takes over combat steering. */
    self->enemy = target;
    self->goalentity = target;
    VectorCopy(target->s.origin, self->monsterinfo.last_sighting);
    self->monsterinfo.trail_time = level.time;
    self->monsterinfo.search_time = level.time + 30.0f;
    FoundTarget(self);
}

static qboolean PurgeMonster_StartWander(edict_t *self,
                                         purge_monster_state_t *state)
{
    if (!self || !state || !purge_monster_wander ||
        purge_monster_wander->value <= 0.0f ||
        (self->svflags & SVF_NOCLIENT) || self->movetarget ||
        (self->monsterinfo.aiflags &
         (AI_STAND_GROUND | AI_COMBAT_POINT | AI_SOUND_TARGET)) ||
        (self->enemy && self->enemy->inuse && self->enemy->health > 0) ||
        !self->monsterinfo.walk)
        return false;

    self->enemy = NULL;
    self->goalentity = NULL;
    if (!state->wandering) {
        state->wandering = true;
        state->wander_yaw = anglemod(self->s.angles[YAW] - 110.0f +
            220.0f * PurgeMonster_Random(state));
        state->next_wander_turn = level.time + 1.5f +
            2.5f * PurgeMonster_Random(state);
        self->ideal_yaw = state->wander_yaw;
        self->monsterinfo.walk(self);
        if (purge_monster_debug && purge_monster_debug->value > 1.0f)
            gi.dprintf("Purge monster %s began idle wandering at %s\n",
                       self->classname ? self->classname : "monster",
                       vtos(self->s.origin));
    }
    return true;
}

static qboolean PurgeMonster_TryJump(edict_t *self,
                                     purge_monster_state_t *state,
                                     float yaw)
{
    vec3_t low_end, raised_start, raised_end, landing_end, floor_point;
    trace_t low_trace, up_trace, high_trace, landing_trace;
    float radians, forward_distance, rise, vertical_speed, horizontal_speed;
    int contents;

    if (!self || !state || !purge_monster_jump ||
        purge_monster_jump->value <= 0.0f ||
        level.time < state->next_jump_time || !self->groundentity ||
        level.time < purge_monster_next_global_jump ||
        self->movetype != MOVETYPE_STEP || self->waterlevel >= 2 ||
        (self->flags & (FL_FLY | FL_SWIM)))
        return false;

    /* Large tanks retain native stair stepping. Setting the cvar to 2 allows
       heavy monsters to jump for experimental maps that need it. */
    if (self->mass > 300 && purge_monster_jump->value < 2.0f)
        return false;

    radians = yaw * M_PI / 180.0f;
    forward_distance = 56.0f;
    rise = self->mass > 300 ? 30.0f : 36.0f;

    VectorCopy(self->s.origin, low_end);
    low_end[0] += cos(radians) * forward_distance;
    low_end[1] += sin(radians) * forward_distance;
    low_trace = gi.trace(self->s.origin, self->mins, self->maxs, low_end,
                         self, MASK_MONSTERSOLID);
    if (low_trace.startsolid || low_trace.allsolid || low_trace.fraction >= 0.80f)
        return false;

    VectorCopy(self->s.origin, raised_start);
    raised_start[2] += rise;
    up_trace = gi.trace(self->s.origin, self->mins, self->maxs, raised_start,
                        self, MASK_MONSTERSOLID);
    if (up_trace.startsolid || up_trace.allsolid || up_trace.fraction < 0.98f)
        return false;

    VectorCopy(raised_start, raised_end);
    raised_end[0] += cos(radians) * forward_distance;
    raised_end[1] += sin(radians) * forward_distance;
    high_trace = gi.trace(raised_start, self->mins, self->maxs, raised_end,
                          self, MASK_MONSTERSOLID);
    if (high_trace.startsolid || high_trace.allsolid || high_trace.fraction < 0.98f)
        return false;

    VectorCopy(raised_end, landing_end);
    landing_end[2] -= 96.0f;
    landing_trace = gi.trace(raised_end, self->mins, self->maxs, landing_end,
                             self, MASK_MONSTERSOLID);
    if (landing_trace.startsolid || landing_trace.allsolid ||
        landing_trace.fraction >= 0.98f || landing_trace.plane.normal[2] < 0.70f)
        return false;

    VectorCopy(landing_trace.endpos, floor_point);
    floor_point[2] += self->mins[2] + 1.0f;
    contents = gi.pointcontents(floor_point);
    if (contents & (CONTENTS_LAVA | CONTENTS_SLIME))
        return false;

    vertical_speed = purge_monster_jump_speed ?
                     purge_monster_jump_speed->value : 250.0f;
    vertical_speed = PurgeMonster_Clampf(vertical_speed, 210.0f, 300.0f);
    horizontal_speed = PurgeMonster_Clampf(vertical_speed * 0.60f,
                                           110.0f, 180.0f);
    self->velocity[0] = cos(radians) * horizontal_speed;
    self->velocity[1] = sin(radians) * horizontal_speed;
    self->velocity[2] = vertical_speed;
    self->groundentity = NULL;
    state->next_jump_time = level.time + 2.50f;
    purge_monster_next_global_jump = level.time + 0.30f;
    state->steering_until = 0.0f;
    if (purge_monster_debug && purge_monster_debug->value > 1.0f)
        gi.dprintf("Purge monster %s jumping at %s\n",
                   self->classname ? self->classname : "monster",
                   vtos(self->s.origin));
    return true;
}

static void PurgeMonster_WeaponProfile(edict_t *self, pb_weapon_t *weapon)
{
    memset(weapon, 0, sizeof(*weapon));
    weapon->id = PURGE_MONSTER_WEAPON_ID;
    weapon->ammo = -1;
    weapon->ammo_per_shot = 0;
    weapon->minimum_range = 0.0f;
    weapon->maximum_range = 1800.0f;
    weapon->utility = 1.0f;

    if (PurgeMonster_NameIs(self, "monster_berserk") ||
        PurgeMonster_NameIs(self, "monster_brain") ||
        PurgeMonster_NameIs(self, "monster_flipper")) {
        weapon->style = PB_WEAPON_MELEE;
        weapon->ideal_range = 54.0f;
        weapon->maximum_range = MELEE_DISTANCE + 28.0f;
        weapon->refire_seconds = 0.85f;
    } else if (PurgeMonster_NameIs(self, "monster_parasite")) {
        weapon->style = PB_WEAPON_HITSCAN;
        weapon->ideal_range = 170.0f;
        weapon->maximum_range = 260.0f;
        weapon->refire_seconds = 1.20f;
    } else if (PurgeMonster_NameIs(self, "monster_gladiator")) {
        weapon->style = PB_WEAPON_HITSCAN;
        weapon->ideal_range = 620.0f;
        weapon->refire_seconds = 1.25f;
    } else if (PurgeMonster_NameIs(self, "monster_gunner")) {
        weapon->style = PB_WEAPON_LOBBED;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->minimum_range = 120.0f;
        weapon->projectile_speed = 600.0f;
        weapon->ideal_range = 430.0f;
        weapon->splash_radius = 120.0f;
        weapon->refire_seconds = 1.05f;
    } else if (PurgeMonster_NameIs(self, "monster_infantry") ||
               PurgeMonster_NameIs(self, "monster_soldier_ss")) {
        weapon->style = PB_WEAPON_HITSCAN;
        weapon->flags = PB_WEAPON_AUTOMATIC;
        weapon->ideal_range = 290.0f;
        weapon->refire_seconds = 0.70f;
    } else if (PurgeMonster_NameIs(self, "monster_soldier_light")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->projectile_speed = 1000.0f;
        weapon->ideal_range = 340.0f;
        weapon->refire_seconds = 0.80f;
    } else if (PurgeMonster_NameIs(self, "monster_soldier")) {
        weapon->style = PB_WEAPON_HITSCAN;
        weapon->ideal_range = 260.0f;
        weapon->refire_seconds = 0.90f;
    } else if (PurgeMonster_NameIs(self, "monster_chick")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->minimum_range = 110.0f;
        weapon->projectile_speed = 650.0f;
        weapon->ideal_range = 480.0f;
        weapon->splash_radius = 120.0f;
        weapon->refire_seconds = 1.20f;
    } else if (PurgeMonster_NameIs(self, "monster_flyer") ||
               PurgeMonster_NameIs(self, "monster_floater") ||
               PurgeMonster_NameIs(self, "monster_hover") ||
               PurgeMonster_NameIs(self, "monster_medic")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->projectile_speed = 1000.0f;
        weapon->ideal_range = PurgeMonster_NameIs(self, "monster_hover") ?
                              420.0f : 310.0f;
        weapon->refire_seconds = 0.85f;
    } else if (PurgeMonster_NameIs(self, "monster_supertank") ||
               PurgeMonster_NameIs(self, "monster_boss2") ||
               PurgeMonster_NameIs(self, "monster_jorg") ||
               PurgeMonster_NameIs(self, "monster_makron")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->minimum_range = 140.0f;
        weapon->projectile_speed = 650.0f;
        weapon->ideal_range = 600.0f;
        weapon->splash_radius = 120.0f;
        weapon->refire_seconds = 1.45f;
    } else if (PurgeMonster_NameIs(self, "monster_tank") ||
               PurgeMonster_NameIs(self, "monster_tank_commander")) {
        weapon->style = PB_WEAPON_PROJECTILE;
        weapon->flags = PB_WEAPON_SPLASH;
        weapon->minimum_range = 120.0f;
        weapon->projectile_speed = 650.0f;
        weapon->ideal_range = 460.0f;
        weapon->splash_radius = 120.0f;
        weapon->refire_seconds = 1.25f;
    } else {
        weapon->style = PB_WEAPON_HITSCAN;
        weapon->ideal_range = 250.0f;
        weapon->refire_seconds = 0.95f;
    }
}

static purge_monster_state_t *PurgeMonster_Find(edict_t *self)
{
    purge_monster_state_t *state;
    for (state = purge_monster_states; state; state = state->next)
        if (state->entity == self)
            return state;
    return NULL;
}

static purge_monster_state_t *PurgeMonster_Create(edict_t *self)
{
    purge_monster_state_t *state;
    purge_monster_profile_t profile;
    pb_config_t config;

    if (!self || !self->inuse || !(self->svflags & SVF_MONSTER) ||
        PurgeMonster_IsScriptedNoncombatant(self) ||
        (purge_monsters && purge_monsters->value <= 0.0f))
        return NULL;
    state = PurgeMonster_Find(self);
    if (state)
        return state;

    state = (purge_monster_state_t *)calloc(1, sizeof(*state));
    if (!state)
        return NULL;
    profile = PurgeMonster_Profile(self);
    config = pb_default_config();
    config.skill = PurgeMonster_EffectiveSkill();
    config.seed = ((uint32_t)(self - g_edicts) + 1u) * UINT32_C(2654435761);
    config.movement_speed = profile.movement_speed;
    config.debug_logging = purge_monster_debug && purge_monster_debug->value > 1.0f;
    state->brain = pb_bot_create(&config);
    if (!state->brain) {
        free(state);
        return NULL;
    }
    state->entity = self;
    state->profile = profile;
    state->previous_health = (float)self->health;
    state->target_id = PB_INVALID_ID;
    state->next_hunt_time = level.time + 0.35f +
        0.08f * (float)(((int)(self - g_edicts) * 7) % 12);
    state->wander_seed = config.seed ^ UINT32_C(0xa511e9b3);
    state->steering_yaw = self->s.angles[YAW];
    state->steering_side = ((int)(self - g_edicts) & 1) ? 1 : -1;
    PurgeMonster_WeaponProfile(self, &state->weapon);
    state->next = purge_monster_states;
    purge_monster_states = state;
    if (purge_monster_debug && purge_monster_debug->value > 0.0f)
        gi.dprintf("Purge monster brain attached to %s (%s) at %s\n",
                   self->classname ? self->classname : "monster",
                   state->profile.description, vtos(self->s.origin));
    return state;
}

static size_t PurgeMonster_BuildEntities(edict_t *self,
                                         purge_monster_state_t *state)
{
    size_t count = 0;
    int index;
    for (index = 1; index < globals.num_edicts &&
                    count < PURGE_MONSTER_ENTITY_CAPACITY; ++index) {
        edict_t *entity = &g_edicts[index];
        pb_entity_t *output;
        if (!entity->inuse || entity == self || (entity->svflags & SVF_NOCLIENT))
            continue;
        if (!entity->client && !(entity->svflags & SVF_MONSTER) &&
            !PurgeMonster_IsProjectile(entity))
            continue;
        if (entity->client && (entity->flags & FL_NOTARGET))
            continue;

        output = &state->entities[count];
        memset(output, 0, sizeof(*output));
        output->id = (uint32_t)index;
        output->position = PurgeMonster_Vector(entity->s.origin);
        output->velocity = PurgeMonster_Vector(entity->velocity);
        output->radius = fabs(entity->mins[0]) > fabs(entity->maxs[0]) ?
                         (float)fabs(entity->mins[0]) : (float)fabs(entity->maxs[0]);
        if (output->radius < 8.0f)
            output->radius = 8.0f;
        output->height = entity->maxs[2] - entity->mins[2];

        if (entity->client || (entity->svflags & SVF_MONSTER)) {
            output->kind = PB_ENTITY_ACTOR;
            output->relationship = entity->client ? PB_RELATION_HOSTILE :
                                                   PB_RELATION_FRIENDLY;
            output->health = (float)entity->health;
            output->maximum_health = (float)entity->max_health;
            if (entity->health > 0 && entity->deadflag == DEAD_NO)
                output->flags |= PB_ENTITY_ALIVE;
            if (entity->groundentity)
                output->flags |= PB_ENTITY_GROUNDED;
            ++count;
            continue;
        }

        output->kind = PB_ENTITY_PROJECTILE;
        output->relationship = entity->owner && entity->owner->client ?
                               PB_RELATION_HOSTILE : PB_RELATION_FRIENDLY;
        output->flags = PB_ENTITY_DANGEROUS;
        output->danger_radius = 300.0f;
        ++count;
    }
    return count;
}

void PurgeMonster_Init(void)
{
    purge_monsters = gi.cvar("purge_monsters", "1", CVAR_ARCHIVE);
    purge_monster_skill = gi.cvar("purge_monster_skill", "0", CVAR_ARCHIVE);
    purge_monster_debug = gi.cvar("purge_monster_debug", "0", 0);
    purge_monster_strafe = gi.cvar("purge_monster_strafe", "0.35", CVAR_ARCHIVE);
    purge_monster_hunt = gi.cvar("purge_monster_hunt", "1", CVAR_ARCHIVE);
    purge_monster_wander = gi.cvar("purge_monster_wander", "1", CVAR_ARCHIVE);
    purge_monster_jump = gi.cvar("purge_monster_jump", "1", CVAR_ARCHIVE);
    purge_monster_jump_speed = gi.cvar("purge_monster_jump_speed", "250", CVAR_ARCHIVE);
    gi.dprintf("Purge single-player monster AI initialized\n");
}

void PurgeMonster_ResetLevel(void)
{
    purge_monster_state_t *state;
    purge_monster_next_global_jump = 0.0f;
    while (purge_monster_states) {
        state = purge_monster_states;
        purge_monster_states = state->next;
        pb_bot_destroy(state->brain);
        free(state);
    }
}

void PurgeMonster_Shutdown(void)
{
    PurgeMonster_ResetLevel();
}

void PurgeMonster_Spawn(edict_t *self)
{
    if (!deathmatch->value)
        PurgeMonster_Create(self);
}

void PurgeMonster_Destroy(edict_t *self)
{
    purge_monster_state_t **link = &purge_monster_states;
    while (*link) {
        purge_monster_state_t *state = *link;
        if (state->entity == self) {
            *link = state->next;
            pb_bot_destroy(state->brain);
            free(state);
            return;
        }
        link = &state->next;
    }
}

void PurgeMonster_Think(edict_t *self)
{
    purge_monster_state_t *state;
    pb_self_t self_state;
    pb_world_t snapshot;
    pb_debug_state_t debug;
    edict_t *target;
    vec3_t target_delta;
    float radius, attack_distance;

    if (!self || !self->inuse || self->health <= 0 ||
        self->deadflag != DEAD_NO || deathmatch->value ||
        (purge_monsters && purge_monsters->value <= 0.0f))
        return;
    state = PurgeMonster_Create(self);
    if (!state)
        return;

    memset(&self_state, 0, sizeof(self_state));
    self_state.id = PurgeMonster_EntityId(self);
    self_state.position = PurgeMonster_Vector(self->s.origin);
    self_state.velocity = PurgeMonster_Vector(self->velocity);
    self_state.view_yaw = self->s.angles[YAW];
    self_state.view_pitch = self->s.angles[PITCH];
    radius = fabs(self->mins[0]) > fabs(self->maxs[0]) ?
             (float)fabs(self->mins[0]) : (float)fabs(self->maxs[0]);
    self_state.radius = radius > 8.0f ? radius : 8.0f;
    self_state.standing_height = self->maxs[2] - self->mins[2];
    self_state.crouching_height = self_state.standing_height;
    self_state.eye_height = self->viewheight;
    self_state.health = (float)self->health;
    self_state.maximum_health = (float)self->max_health;
    self_state.air_remaining = self->air_finished - level.time;
    self_state.grounded = self->groundentity != NULL;
    self_state.submerged = self->waterlevel >= 2;
    self_state.in_hazard = self->watertype & (CONTENTS_LAVA | CONTENTS_SLIME);
    self_state.was_damaged = state->previous_health > (float)self->health;
    if (self_state.was_damaged && self->enemy)
        self_state.last_damage_origin = PurgeMonster_Vector(self->enemy->s.origin);
    self_state.weapons = &state->weapon;
    self_state.weapon_count = 1;
    self_state.active_weapon_id = PURGE_MONSTER_WEAPON_ID;

    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.time_seconds = level.time;
    snapshot.delta_seconds = FRAMETIME;
    snapshot.entity_count = PurgeMonster_BuildEntities(self, state);
    snapshot.entities = state->entities;
    snapshot.trace = PurgeMonster_Trace;
    snapshot.trace_user = state;

    state->command_valid = pb_bot_update(state->brain, &snapshot, &self_state,
                                         &state->command);
    state->previous_health = (float)self->health;
    if (!state->command_valid)
        return;

    pb_bot_get_debug_state(state->brain, &debug);
    state->target_id = debug.target_id;
    if (state->target_id == PB_INVALID_ID ||
        state->target_id >= (uint32_t)globals.num_edicts) {
        if (PurgeMonster_StartWander(self, state))
            return;
        state->wandering = false;
        PurgeMonster_StartHunt(self, state);
        return;
    }
    target = &g_edicts[state->target_id];
    if (!target->inuse || !target->client || target->health <= 0 ||
        (target->flags & FL_NOTARGET))
        return;

    if (self->enemy != target) {
        self->enemy = target;
        self->goalentity = target;
        FoundTarget(self);
    }
    state->wandering = false;
    self->goalentity = target;
    self->show_hostile = level.time + 1.0f;

    /* Medic resurrection, mutant leaps, and the boss attack sequences depend
       on their custom checkattack state machines. ai_run executes those after
       this update; Purge supplies acquisition but does not bypass them. */
    if (state->profile.control == PURGE_CONTROL_NATIVE_COMBAT)
        return;

    self->ideal_yaw = state->command.look_yaw;
    VectorSubtract(target->s.origin, self->s.origin, target_delta);
    attack_distance = VectorLength(target_delta);

    if (self->monsterinfo.melee && state->profile.melee_range > 0.0f &&
        attack_distance <= state->profile.melee_range &&
        level.time >= state->next_attack_time && visible(self, target) &&
        PurgeMonster_CanStartAttack(self)) {
        self->monsterinfo.melee(self);
        state->next_attack_time = level.time + state->weapon.refire_seconds;
        self->monsterinfo.attack_finished = state->next_attack_time;
    } else if ((state->command.actions & PB_ACTION_ATTACK) &&
               self->monsterinfo.attack &&
               attack_distance >= state->weapon.minimum_range &&
               (state->weapon.maximum_range <= 0.0f ||
                attack_distance <= state->weapon.maximum_range) &&
               level.time >= state->next_attack_time &&
               visible(self, target) && PurgeMonster_CanStartAttack(self)) {
        self->monsterinfo.attack(self);
        state->next_attack_time = level.time + state->weapon.refire_seconds;
        self->monsterinfo.attack_finished = state->next_attack_time;
    }
}

qboolean PurgeMonster_Walk(edict_t *self, float distance)
{
    purge_monster_state_t *state;
    float move_distance, candidate_yaw;
    int attempt, direction;
    static const float offsets[7] = {45.0f, -45.0f, 90.0f, -90.0f,
                                      135.0f, -135.0f, 180.0f};

    if (!self || deathmatch->value)
        return false;
    state = PurgeMonster_Find(self);
    if (!state || !state->wandering || state->target_id != PB_INVALID_ID)
        return false;
    if ((self->enemy && self->enemy->inuse && self->enemy->health > 0) ||
        self->movetarget ||
        (self->monsterinfo.aiflags &
         (AI_STAND_GROUND | AI_COMBAT_POINT | AI_SOUND_TARGET))) {
        state->wandering = false;
        return false;
    }

    if (level.time >= state->next_wander_turn) {
        state->wander_yaw = anglemod(state->wander_yaw - 70.0f +
            140.0f * PurgeMonster_Random(state));
        state->next_wander_turn = level.time + 1.5f +
            3.0f * PurgeMonster_Random(state);
    }
    self->ideal_yaw = state->wander_yaw;
    M_ChangeYaw(self);
    move_distance = fabs(distance);
    if (move_distance <= 0.0f)
        return true;
    if (M_walkmove(self, self->s.angles[YAW], move_distance))
        return true;

    /* A blocked idle monster tries broad, stable turns. Native M_walkmove
       supplies stair stepping and ledge checks, so roaming never uses the
       combat jump path or blindly walks over a drop. */
    direction = PurgeMonster_Random(state) < 0.5f ? -1 : 1;
    for (attempt = 0; attempt < 7; ++attempt) {
        candidate_yaw = anglemod(state->wander_yaw +
                        offsets[attempt] * (float)direction);
        if (M_walkmove(self, candidate_yaw, move_distance)) {
            state->wander_yaw = candidate_yaw;
            state->next_wander_turn = level.time + 1.5f +
                2.0f * PurgeMonster_Random(state);
            self->ideal_yaw = candidate_yaw;
            return true;
        }
    }

    state->wander_yaw = anglemod(state->wander_yaw + 180.0f);
    state->next_wander_turn = level.time + 0.5f;
    self->ideal_yaw = state->wander_yaw;
    return true;
}

qboolean PurgeMonster_Run(edict_t *self, float distance)
{
    purge_monster_state_t *state;
    float forward, side, magnitude, radians, yaw, move_distance;
    float lookahead, side_yaw, side_clearance, strafe_scale;
    float chase_yaw, candidate_yaw;
    int attempt;

    if (!self || deathmatch->value ||
        (self->monsterinfo.aiflags & (AI_COMBAT_POINT | AI_SOUND_TARGET)))
        return false;
    state = PurgeMonster_Find(self);
    if (!state)
        return false;
    if (!self->enemy || !self->enemy->inuse ||
        (!(self->monsterinfo.aiflags & AI_SOUND_TARGET) &&
         self->enemy->health <= 0)) {
        self->enemy = NULL;
        self->goalentity = NULL;
        self->monsterinfo.aiflags &= ~AI_SOUND_TARGET;
        state->target_id = PB_INVALID_ID;
        state->command_valid = false;
        state->wandering = false;
        if (PurgeMonster_StartWander(self, state))
            return true;
        if (self->monsterinfo.stand)
            self->monsterinfo.stand(self);
        return true;
    }
    if (!state->command_valid)
        return false;
    if (state->profile.control == PURGE_CONTROL_NATIVE_COMBAT)
        return false;

    /* Outside visible Purge combat, leave movement entirely to Quake II's
       proven player-trail/step code. Revision 4 evaluated a jump after every
       blocked hunt step, which could produce many simultaneous takeoffs. */
    if (state->target_id == PB_INVALID_ID)
        return false;

    forward = state->command.forward_move;
    strafe_scale = purge_monster_strafe ? purge_monster_strafe->value : 0.35f;
    strafe_scale = PurgeMonster_Clampf(strafe_scale, 0.0f, 1.0f);
    side = state->command.side_move * strafe_scale;

    /* Player bots can change direction instantly. Quake II monsters are moved
       by animation distances and have much larger collision boxes, so a full
       player-style strafe makes them scrape and alternate along corridor
       walls. Remove the lateral component when there is not a full body width
       of clearance on the requested side. */
    if (fabs(side) > 0.05f) {
        lookahead = 24.0f + 1.5f *
            (fabs(self->maxs[0]) > fabs(self->mins[0]) ?
             fabs(self->maxs[0]) : fabs(self->mins[0]));
        side_yaw = state->command.look_yaw + (side > 0.0f ? -90.0f : 90.0f);
        side_clearance = PurgeMonster_WalkFraction(self, side_yaw, lookahead);
        if (side_clearance < 0.85f)
            side = 0.0f;
        else if (side_clearance < 1.0f)
            side *= (side_clearance - 0.85f) / 0.15f;
    }

    magnitude = sqrt(forward * forward + side * side);
    self->ideal_yaw = state->command.look_yaw;
    M_ChangeYaw(self);
    if (magnitude < 0.05f || distance == 0.0f)
        return true;
    if (magnitude > 1.0f)
        magnitude = 1.0f;

    /* The Purge command is relative to the Purge brain's view, represented by
       command.look_yaw. Using the monster model's slower body angle here made
       the same command rotate from frame to frame and produced visible jitter. */
    radians = state->command.look_yaw * M_PI / 180.0f;
    yaw = atan2(sin(radians) * forward - cos(radians) * side,
                cos(radians) * forward + sin(radians) * side) * 180.0f / M_PI;
    /* The animation already defines the monster's intended speed. The
       normalized Purge input selects direction; scaling the animation step by
       its magnitude made combat movement crawl at roughly one quarter speed. */
    move_distance = fabs(distance);

    /* Keep an obstacle-avoidance choice briefly instead of selecting a new
       side every animation frame. This is especially important in the narrow
       turns and doorways in the Dread maps. */
    if (level.time < state->steering_until) {
        if (M_walkmove(self, state->steering_yaw, move_distance))
            return true;
        state->steering_until = 0.0f;
    }
    if (M_walkmove(self, yaw, move_distance)) {
        state->steering_yaw = yaw;
        return true;
    }

    /* Only an explicit Purge safety request may start a jump. The real native
       step has already failed above, so ordinary stairs never reach here. */
    if (state->command.actions & PB_ACTION_JUMP) {
        if (PurgeMonster_TryJump(self, state, yaw))
            return true;
    }

    chase_yaw = state->command.look_yaw + (forward < -0.05f ? 180.0f : 0.0f);
    for (attempt = 0; attempt < 7; ++attempt) {
        static const float offsets[7] = {0.0f, 30.0f, 60.0f, 90.0f,
                                         -30.0f, -60.0f, -90.0f};
        float offset = offsets[attempt];
        if (offset != 0.0f)
            offset *= (float)state->steering_side;
        candidate_yaw = chase_yaw + offset;
        if (M_walkmove(self, candidate_yaw, move_distance)) {
            state->steering_yaw = candidate_yaw;
            state->steering_until = level.time + 0.45f;
            if (offset != 0.0f)
                state->steering_side = offset > 0.0f ? 1 : -1;
            return true;
        }
    }

    /* Retain the engine's proven step/chase fallback for ledges, stairs, and
       unusual map geometry after deterministic corridor steering is exhausted. */
    if (self->goalentity) {
        self->ideal_yaw = chase_yaw;
        M_MoveToGoal(self, move_distance);
    }
    return true;
}
