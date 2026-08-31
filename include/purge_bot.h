#ifndef PURGE_BOT_H
#define PURGE_BOT_H

/*
 * Purge Bot - engine-neutral C11 bot decision library.
 *
 * The library reads an immutable world snapshot and emits normalized player
 * commands. It never moves entities, fires weapons, or calls game code.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PB_INVALID_ID UINT32_MAX
#define PB_INVALID_INDEX UINT32_MAX

typedef struct pb_bot pb_bot_t;

typedef struct pb_vec3 {
    float x;
    float y;
    float z;
} pb_vec3_t;

typedef enum pb_entity_kind {
    PB_ENTITY_ACTOR = 1,
    PB_ENTITY_ITEM,
    PB_ENTITY_PROJECTILE,
    PB_ENTITY_OBJECTIVE
} pb_entity_kind_t;

typedef enum pb_relationship {
    PB_RELATION_NEUTRAL = 0,
    PB_RELATION_FRIENDLY,
    PB_RELATION_HOSTILE
} pb_relationship_t;

typedef enum pb_item_kind {
    PB_ITEM_NONE = 0,
    PB_ITEM_HEALTH,
    PB_ITEM_ARMOR,
    PB_ITEM_AMMO,
    PB_ITEM_WEAPON,
    PB_ITEM_POWERUP,
    PB_ITEM_OBJECTIVE
} pb_item_kind_t;

typedef enum pb_weapon_style {
    PB_WEAPON_HITSCAN = 0,
    PB_WEAPON_PROJECTILE,
    PB_WEAPON_LOBBED,
    PB_WEAPON_MELEE
} pb_weapon_style_t;

enum pb_entity_flags {
    PB_ENTITY_ALIVE       = 1u << 0,
    PB_ENTITY_INVULNERABLE = 1u << 1,
    PB_ENTITY_DANGEROUS   = 1u << 2,
    PB_ENTITY_GROUNDED    = 1u << 3,
    PB_ENTITY_HIDDEN      = 1u << 4
};

enum pb_weapon_flags {
    PB_WEAPON_AUTOMATIC   = 1u << 0,
    PB_WEAPON_SPLASH      = 1u << 1,
    PB_WEAPON_CHARGE      = 1u << 2
};

enum pb_contents {
    PB_CONTENTS_SOLID     = 1u << 0,
    PB_CONTENTS_HAZARD    = 1u << 1,
    PB_CONTENTS_WATER     = 1u << 2
};

enum pb_powerups {
    PB_POWERUP_OFFENSE    = 1u << 0,
    PB_POWERUP_DEFENSE    = 1u << 1,
    PB_POWERUP_BREATHING  = 1u << 2,
    PB_POWERUP_HAZARD     = 1u << 3
};

enum pb_actions {
    PB_ACTION_ATTACK      = 1u << 0,
    PB_ACTION_JUMP        = 1u << 1,
    PB_ACTION_CROUCH      = 1u << 2,
    PB_ACTION_USE_POWERUP = 1u << 3
};

enum pb_nav_flags {
    PB_NAV_ELEVATOR = 1u << 0,
    PB_NAV_TELEPORT = 1u << 1,
    PB_NAV_DOOR     = 1u << 2,
    PB_NAV_BUTTON   = 1u << 3,
    PB_NAV_LADDER   = 1u << 4
};

typedef enum pb_tactic {
    PB_TACTIC_ROAM = 0,
    PB_TACTIC_SCAVENGE,
    PB_TACTIC_PURSUE,
    PB_TACTIC_ENGAGE,
    PB_TACTIC_RECOVER,
    PB_TACTIC_EVADE
} pb_tactic_t;

typedef struct pb_weapon {
    uint32_t id;
    pb_weapon_style_t style;
    uint32_t flags;
    int ammo;                   /* negative means unlimited */
    int ammo_per_shot;          /* zero is valid for non-ammo weapons */
    float projectile_speed;
    float minimum_range;
    float ideal_range;
    float maximum_range;
    float splash_radius;
    float refire_seconds;
    float utility;
} pb_weapon_t;

typedef struct pb_entity {
    uint32_t id;
    pb_entity_kind_t kind;
    pb_relationship_t relationship;
    pb_item_kind_t item_kind;
    uint32_t flags;
    pb_vec3_t position;
    pb_vec3_t velocity;
    float radius;
    float height;
    float health;
    float maximum_health;
    float value;
    float danger_radius;        /* projectile awareness radius; 0 selects 280 */
} pb_entity_t;

typedef struct pb_self {
    uint32_t id;
    pb_vec3_t position;
    pb_vec3_t velocity;
    pb_vec3_t last_damage_origin;
    float view_yaw;
    float view_pitch;
    float radius;
    float standing_height;
    float crouching_height;
    float eye_height;
    float health;
    float maximum_health;
    float armor;
    float air_remaining;
    int grounded;
    int submerged;
    int in_hazard;
    int was_damaged;
    uint32_t usable_powerups;
    const pb_weapon_t *weapons;
    size_t weapon_count;
    uint32_t active_weapon_id;
    int weapon_busy;
} pb_self_t;

typedef struct pb_trace_result {
    float fraction;
    pb_vec3_t end_position;
    uint32_t hit_entity_id;
    uint32_t contents;
    int starts_solid;
} pb_trace_result_t;

typedef pb_trace_result_t (*pb_trace_fn)(
    void *user,
    pb_vec3_t start,
    pb_vec3_t end,
    float radius,
    float height,
    uint32_t contents_mask);

typedef struct pb_world {
    double time_seconds;
    float delta_seconds;
    const pb_entity_t *entities;
    size_t entity_count;
    pb_trace_fn trace;
    void *trace_user;
} pb_world_t;

typedef struct pb_config {
    int skill;                  /* 1 through 10 */
    uint32_t seed;              /* 0 selects a fixed non-zero default */
    size_t maximum_nav_nodes;   /* 0 selects 2048 */
    size_t maximum_nav_links;   /* per node; 0 selects 8 */
    float movement_speed;       /* nominal units/second; 0 selects 300 */
    float memory_seconds;       /* target memory; 0 selects skill scaling */
    int debug_logging;
    void (*log)(void *user, const char *message);
    void *log_user;
} pb_config_t;

typedef struct pb_command {
    float look_yaw;
    float look_pitch;
    float forward_move;         /* normalized -1 through 1 */
    float side_move;            /* normalized -1 through 1 */
    float up_move;              /* normalized -1 through 1 */
    uint32_t actions;
    uint32_t selected_weapon_id;
    uint32_t focus_entity_id;
    uint32_t use_powerup;
} pb_command_t;

typedef struct pb_debug_state {
    uint32_t target_id;
    uint32_t pickup_id;
    uint32_t route_goal;
    size_t route_length;
    size_t route_position;
    int retreating;
    int remembered_unreachable;
    pb_tactic_t tactic;
    float local_danger;
} pb_debug_state_t;

pb_config_t pb_default_config(void);
pb_bot_t *pb_bot_create(const pb_config_t *config);
void pb_bot_destroy(pb_bot_t *bot);
/* Resets behavior and memory while preserving the loaded navigation graph. */
void pb_bot_reset(pb_bot_t *bot, uint32_t seed);

uint32_t pb_bot_nav_add_node(pb_bot_t *bot, pb_vec3_t position, uint32_t flags);
int pb_bot_nav_link(pb_bot_t *bot, uint32_t first, uint32_t second,
                    float cost, int bidirectional);
void pb_bot_nav_clear(pb_bot_t *bot);

/* Returns 1 when a command was produced and 0 for invalid input. */
int pb_bot_update(pb_bot_t *bot, const pb_world_t *world,
                  const pb_self_t *self, pb_command_t *command);

void pb_bot_get_debug_state(const pb_bot_t *bot, pb_debug_state_t *state);

#ifdef __cplusplus
}
#endif

#endif
