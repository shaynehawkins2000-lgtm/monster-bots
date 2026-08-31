#include "purge_bot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expression); \
        return 0; \
    } \
} while (0)

static pb_self_t make_self(const pb_weapon_t *weapons, size_t weapon_count,
                           uint32_t active_weapon)
{
    pb_self_t self_state;
    memset(&self_state, 0, sizeof(self_state));
    self_state.id = 1;
    self_state.radius = 16.0f;
    self_state.standing_height = 56.0f;
    self_state.crouching_height = 32.0f;
    self_state.eye_height = 24.0f;
    self_state.health = 100.0f;
    self_state.maximum_health = 100.0f;
    self_state.grounded = 1;
    self_state.air_remaining = 12.0f;
    self_state.weapons = weapons;
    self_state.weapon_count = weapon_count;
    self_state.active_weapon_id = active_weapon;
    return self_state;
}

static pb_entity_t make_enemy(float x, float y)
{
    pb_entity_t enemy;
    memset(&enemy, 0, sizeof(enemy));
    enemy.id = 90;
    enemy.kind = PB_ENTITY_ACTOR;
    enemy.relationship = PB_RELATION_HOSTILE;
    enemy.flags = PB_ENTITY_ALIVE | PB_ENTITY_GROUNDED;
    enemy.position.x = x;
    enemy.position.y = y;
    enemy.radius = 16.0f;
    enemy.height = 56.0f;
    enemy.health = 100.0f;
    enemy.maximum_health = 100.0f;
    return enemy;
}

static int test_invalid_input(void)
{
    pb_config_t config = pb_default_config();
    pb_bot_t *bot = pb_bot_create(&config);
    pb_world_t world;
    pb_self_t self_state;
    pb_command_t command;
    memset(&world, 0, sizeof(world));
    memset(&self_state, 0, sizeof(self_state));
    CHECK(bot != NULL);
    CHECK(pb_bot_update(NULL, &world, &self_state, &command) == 0);
    CHECK(pb_bot_update(bot, NULL, &self_state, &command) == 0);
    CHECK(pb_bot_update(bot, &world, NULL, &command) == 0);
    CHECK(pb_bot_update(bot, &world, &self_state, NULL) == 0);
    pb_bot_destroy(bot);
    return 1;
}

static int test_target_and_fire(void)
{
    pb_config_t config = pb_default_config();
    pb_weapon_t weapon;
    pb_entity_t enemy = make_enemy(500.0f, 0.0f);
    pb_self_t self_state;
    pb_world_t world;
    pb_command_t command;
    pb_debug_state_t debug;
    pb_bot_t *bot;
    int frame, fired = 0;

    memset(&weapon, 0, sizeof(weapon));
    weapon.id = 10;
    weapon.style = PB_WEAPON_HITSCAN;
    weapon.flags = PB_WEAPON_AUTOMATIC;
    weapon.ammo = -1;
    weapon.ammo_per_shot = 1;
    weapon.ideal_range = 500.0f;
    weapon.maximum_range = 1200.0f;
    weapon.utility = 80.0f;
    self_state = make_self(&weapon, 1, weapon.id);
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    world.entities = &enemy;
    world.entity_count = 1;
    config.skill = 8;
    config.seed = 99;
    bot = pb_bot_create(&config);
    CHECK(bot != NULL);

    for (frame = 0; frame < 120; ++frame) {
        world.time_seconds = frame * world.delta_seconds;
        CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
        CHECK(command.focus_entity_id == enemy.id);
        CHECK(isfinite(command.look_yaw));
        CHECK(isfinite(command.look_pitch));
        CHECK(fabsf(command.forward_move) <= 1.0f);
        CHECK(fabsf(command.side_move) <= 1.0f);
        if (command.actions & PB_ACTION_ATTACK) fired = 1;
        self_state.view_yaw = command.look_yaw;
        self_state.view_pitch = command.look_pitch;
    }
    CHECK(fired);
    pb_bot_get_debug_state(bot, &debug);
    CHECK(debug.target_id == enemy.id);
    pb_bot_destroy(bot);
    return 1;
}

static int test_weapon_selection(void)
{
    pb_config_t config = pb_default_config();
    pb_weapon_t weapons[2];
    pb_entity_t enemy = make_enemy(600.0f, 0.0f);
    pb_self_t self_state;
    pb_world_t world;
    pb_command_t command;
    pb_bot_t *bot;

    memset(weapons, 0, sizeof(weapons));
    weapons[0].id = 20;
    weapons[0].style = PB_WEAPON_MELEE;
    weapons[0].ammo = -1;
    weapons[0].ideal_range = 40.0f;
    weapons[0].maximum_range = 90.0f;
    weapons[0].utility = 100.0f;
    weapons[1].id = 21;
    weapons[1].style = PB_WEAPON_HITSCAN;
    weapons[1].ammo = 30;
    weapons[1].ammo_per_shot = 1;
    weapons[1].ideal_range = 600.0f;
    weapons[1].maximum_range = 1600.0f;
    weapons[1].utility = 85.0f;
    self_state = make_self(weapons, 2, weapons[0].id);
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    world.entities = &enemy;
    world.entity_count = 1;
    bot = pb_bot_create(&config);
    CHECK(bot != NULL);
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(command.selected_weapon_id == weapons[1].id);
    pb_bot_destroy(bot);
    return 1;
}

static int test_survival_and_navigation_api(void)
{
    pb_config_t config = pb_default_config();
    pb_self_t self_state = make_self(NULL, 0, PB_INVALID_ID);
    pb_world_t world;
    pb_command_t command;
    pb_bot_t *bot = pb_bot_create(&config);
    uint32_t first, second;
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    CHECK(bot != NULL);
    first = pb_bot_nav_add_node(bot, (pb_vec3_t){0.0f, 0.0f, 0.0f}, 0);
    second = pb_bot_nav_add_node(bot, (pb_vec3_t){100.0f, 0.0f, 0.0f}, PB_NAV_DOOR);
    CHECK(first != PB_INVALID_INDEX);
    CHECK(second != PB_INVALID_INDEX);
    CHECK(pb_bot_nav_link(bot, first, second, 0.0f, 1));

    self_state.in_hazard = 1;
    self_state.usable_powerups = PB_POWERUP_HAZARD;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(command.actions & PB_ACTION_USE_POWERUP);
    CHECK(command.use_powerup == PB_POWERUP_HAZARD);
    pb_bot_reset(bot, 123);
    pb_bot_nav_clear(bot);
    pb_bot_destroy(bot);
    return 1;
}

static pb_trace_result_t short_trace(void *user, pb_vec3_t start, pb_vec3_t end,
                                     float radius, float height,
                                     uint32_t contents_mask)
{
    pb_trace_result_t result;
    float dx = end.x - start.x;
    float dy = end.y - start.y;
    float dz = end.z - start.z;
    (void)user;
    (void)radius;
    (void)height;
    (void)contents_mask;
    memset(&result, 0, sizeof(result));
    result.fraction = dx * dx + dy * dy + dz * dz <= 150.0f * 150.0f ? 1.0f : 0.25f;
    result.end_position = end;
    result.hit_entity_id = PB_INVALID_ID;
    return result;
}

static int test_astar_route(void)
{
    pb_config_t config = pb_default_config();
    pb_entity_t health;
    pb_self_t self_state = make_self(NULL, 0, PB_INVALID_ID);
    pb_world_t world;
    pb_command_t command;
    pb_debug_state_t debug;
    pb_bot_t *bot = pb_bot_create(&config);
    uint32_t nodes[4];
    size_t i;

    CHECK(bot != NULL);
    for (i = 0; i < 4; ++i) {
        nodes[i] = pb_bot_nav_add_node(bot, (pb_vec3_t){(float)i * 100.0f, 0.0f, 0.0f}, 0);
        CHECK(nodes[i] != PB_INVALID_INDEX);
        if (i > 0) CHECK(pb_bot_nav_link(bot, nodes[i - 1], nodes[i], 100.0f, 1));
    }
    memset(&health, 0, sizeof(health));
    health.id = 77;
    health.kind = PB_ENTITY_ITEM;
    health.item_kind = PB_ITEM_HEALTH;
    health.position.x = 300.0f;
    health.value = 50.0f;
    self_state.health = 60.0f;
    self_state.grounded = 0;
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    world.entities = &health;
    world.entity_count = 1;
    world.trace = short_trace;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    pb_bot_get_debug_state(bot, &debug);
    CHECK(debug.pickup_id == health.id);
    CHECK(debug.route_length == 3); /* The starting node is not a movement step. */
    CHECK(command.forward_move > 0.05f);
    pb_bot_destroy(bot);
    return 1;
}

typedef struct jump_trace_context {
    int jump_clearance;
} jump_trace_context_t;

static pb_trace_result_t jump_trace(void *user, pb_vec3_t start, pb_vec3_t end,
                                    float radius, float height,
                                    uint32_t contents_mask)
{
    jump_trace_context_t *context = (jump_trace_context_t *)user;
    pb_trace_result_t result;
    (void)contents_mask;
    memset(&result, 0, sizeof(result));
    result.end_position = end;
    result.hit_entity_id = PB_INVALID_ID;
    if (radius == 0.0f && height == 0.0f) {
        result.fraction = 1.0f;
    } else if (end.z < start.z) {
        result.fraction = 0.5f;
        result.contents = PB_CONTENTS_SOLID;
    } else if (start.z > 1.0f && context->jump_clearance) {
        result.fraction = 1.0f;
    } else {
        result.fraction = 0.25f;
    }
    return result;
}

static int test_jump_clearance_and_cooldown(void)
{
    pb_config_t config = pb_default_config();
    pb_entity_t enemy = make_enemy(500.0f, 0.0f);
    pb_self_t self_state = make_self(NULL, 0, PB_INVALID_ID);
    pb_world_t world;
    pb_command_t command;
    jump_trace_context_t trace_context;
    pb_bot_t *bot;

    config.seed = 1234;
    bot = pb_bot_create(&config);
    CHECK(bot != NULL);
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 0.1f;
    world.entities = &enemy;
    world.entity_count = 1;
    world.trace = jump_trace;
    world.trace_user = &trace_context;
    trace_context.jump_clearance = 1;

    world.time_seconds = 0.0;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(command.actions & PB_ACTION_JUMP);

    world.time_seconds = 0.1;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(!(command.actions & PB_ACTION_JUMP));

    world.time_seconds = 2.0;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(command.actions & PB_ACTION_JUMP);

    pb_bot_reset(bot, 1234);
    trace_context.jump_clearance = 0;
    world.time_seconds = 0.0;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(!(command.actions & PB_ACTION_JUMP));
    pb_bot_destroy(bot);
    return 1;
}

static int test_utility_tactics(void)
{
    pb_config_t config = pb_default_config();
    pb_weapon_t weapon;
    pb_entity_t entities[2];
    pb_self_t self_state;
    pb_world_t world;
    pb_command_t command;
    pb_debug_state_t debug;
    pb_bot_t *bot;

    memset(&weapon, 0, sizeof(weapon));
    weapon.id = 40;
    weapon.style = PB_WEAPON_HITSCAN;
    weapon.ammo = -1;
    weapon.ammo_per_shot = 1;
    weapon.ideal_range = 400.0f;
    weapon.maximum_range = 1200.0f;
    weapon.utility = 80.0f;
    self_state = make_self(&weapon, 1, weapon.id);
    entities[0] = make_enemy(280.0f, 0.0f);
    entities[0].flags |= PB_ENTITY_DANGEROUS | PB_ENTITY_INVULNERABLE;
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    world.entities = entities;
    world.entity_count = 1;
    config.seed = 321;
    bot = pb_bot_create(&config);
    CHECK(bot != NULL);

    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    pb_bot_get_debug_state(bot, &debug);
    CHECK(debug.tactic == PB_TACTIC_EVADE);
    CHECK(debug.local_danger > 1.0f);

    pb_bot_reset(bot, 321);
    entities[0] = make_enemy(500.0f, 0.0f);
    memset(&entities[1], 0, sizeof(entities[1]));
    entities[1].id = 91;
    entities[1].kind = PB_ENTITY_ITEM;
    entities[1].item_kind = PB_ITEM_HEALTH;
    entities[1].position.y = 80.0f;
    entities[1].value = 50.0f;
    world.entity_count = 2;
    self_state.health = 20.0f;
    self_state.was_damaged = 1;
    self_state.last_damage_origin = entities[0].position;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    pb_bot_get_debug_state(bot, &debug);
    CHECK(debug.tactic == PB_TACTIC_RECOVER);
    CHECK(debug.pickup_id == entities[1].id);
    pb_bot_destroy(bot);
    return 1;
}

static int test_influence_aware_astar(void)
{
    pb_config_t config = pb_default_config();
    pb_entity_t entities[2];
    pb_self_t self_state = make_self(NULL, 0, PB_INVALID_ID);
    pb_world_t world;
    pb_command_t command;
    pb_debug_state_t debug;
    pb_bot_t *bot = pb_bot_create(&config);
    uint32_t start, upper, lower, goal;

    CHECK(bot != NULL);
    start = pb_bot_nav_add_node(bot, (pb_vec3_t){0.0f, 0.0f, 0.0f}, 0);
    upper = pb_bot_nav_add_node(bot, (pb_vec3_t){100.0f, 100.0f, 0.0f}, 0);
    lower = pb_bot_nav_add_node(bot, (pb_vec3_t){100.0f, -100.0f, 0.0f}, 0);
    goal = pb_bot_nav_add_node(bot, (pb_vec3_t){200.0f, 0.0f, 0.0f}, 0);
    CHECK(start != PB_INVALID_INDEX && upper != PB_INVALID_INDEX &&
          lower != PB_INVALID_INDEX && goal != PB_INVALID_INDEX);
    CHECK(pb_bot_nav_link(bot, start, upper, 141.5f, 1));
    CHECK(pb_bot_nav_link(bot, upper, goal, 141.5f, 1));
    CHECK(pb_bot_nav_link(bot, start, lower, 141.5f, 1));
    CHECK(pb_bot_nav_link(bot, lower, goal, 141.5f, 1));

    memset(entities, 0, sizeof(entities));
    entities[0].id = 92;
    entities[0].kind = PB_ENTITY_ITEM;
    entities[0].item_kind = PB_ITEM_HEALTH;
    entities[0].position.x = 200.0f;
    entities[0].value = 50.0f;
    entities[1].id = 93;
    entities[1].kind = PB_ENTITY_PROJECTILE;
    entities[1].relationship = PB_RELATION_HOSTILE;
    entities[1].position.x = 100.0f;
    entities[1].position.y = 100.0f;
    entities[1].danger_radius = 280.0f;
    self_state.health = 60.0f;
    self_state.grounded = 0;
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    world.entities = entities;
    world.entity_count = 2;
    world.trace = short_trace;

    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    pb_bot_get_debug_state(bot, &debug);
    CHECK(debug.tactic == PB_TACTIC_SCAVENGE);
    CHECK(debug.route_length == 2);
    CHECK(command.side_move > 0.04f); /* Lower branch avoids the projectile. */
    pb_bot_destroy(bot);
    return 1;
}

static int test_movement_smoothing(void)
{
    pb_config_t config = pb_default_config();
    pb_entity_t health;
    pb_self_t self_state = make_self(NULL, 0, PB_INVALID_ID);
    pb_world_t world;
    pb_command_t command;
    pb_bot_t *bot;
    float first_forward;

    memset(&health, 0, sizeof(health));
    health.id = 94;
    health.kind = PB_ENTITY_ITEM;
    health.item_kind = PB_ITEM_HEALTH;
    health.position.x = 200.0f;
    health.value = 50.0f;
    self_state.health = 60.0f;
    memset(&world, 0, sizeof(world));
    world.delta_seconds = 0.1f;
    world.entities = &health;
    world.entity_count = 1;
    config.seed = 456;
    bot = pb_bot_create(&config);
    CHECK(bot != NULL);

    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    first_forward = command.forward_move;
    CHECK(first_forward > 0.25f && first_forward < 0.75f);

    health.position.x = -200.0f;
    world.time_seconds = 0.1;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(command.forward_move >= -0.01f); /* Reversal passes through neutral. */
    CHECK(command.forward_move < first_forward);

    world.time_seconds = 0.2;
    CHECK(pb_bot_update(bot, &world, &self_state, &command) == 1);
    CHECK(command.forward_move < -0.05f);
    CHECK(command.forward_move > -0.75f);
    pb_bot_destroy(bot);
    return 1;
}

int main(void)
{
    int passed = 0;
    passed += test_invalid_input();
    passed += test_target_and_fire();
    passed += test_weapon_selection();
    passed += test_survival_and_navigation_api();
    passed += test_astar_route();
    passed += test_jump_clearance_and_cooldown();
    passed += test_utility_tactics();
    passed += test_influence_aware_astar();
    passed += test_movement_smoothing();
    if (passed != 9) return 1;
    printf("Purge Bot: %d tests passed.\n", passed);
    return 0;
}
