#include "purge_bot.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PB_PI 3.14159265358979323846f
#define PB_UNREACHABLE_COUNT 8

typedef struct pb_nav_node {
    pb_vec3_t position;
    uint32_t flags;
    size_t link_count;
} pb_nav_node_t;

typedef struct pb_tactical_choice {
    pb_tactic_t tactic;
    const pb_entity_t *pickup;
    float score;
} pb_tactical_choice_t;

struct pb_bot {
    pb_config_t config;
    uint32_t rng;

    pb_nav_node_t *nodes;
    uint32_t *links;
    float *link_costs;
    size_t node_count;
    size_t node_capacity;
    size_t links_per_node;

    float *route_cost;
    int32_t *route_previous;
    uint8_t *route_closed;
    uint32_t *heap;
    int32_t *heap_position;
    size_t heap_count;
    uint32_t *route;
    float route_heuristic_scale;
    size_t route_count;
    size_t route_position;
    uint32_t route_goal;
    double next_route_time;
    double next_roam_time;

    uint32_t target_id;
    uint32_t pickup_id;
    pb_vec3_t last_sighting;
    pb_vec3_t tracked_velocity;
    double target_memory_until;
    double next_enemy_scan;
    double target_acquired_time;

    float view_yaw;
    float view_pitch;
    float aim_error_yaw;
    float aim_error_pitch;
    double next_aim_error_time;
    double next_shot_time;
    double fire_until_time;
    double fire_pause_until;
    double next_weapon_time;
    double next_powerup_time;

    float aggression;
    float lead_scale;
    pb_tactic_t tactic;
    float local_danger;
    double tactic_commit_until;
    double objective_commit_until;
    pb_vec3_t evasion_target;
    double evasion_target_until;
    float projectile_avoid_side;
    double projectile_avoid_until;
    float recovery_forward;
    float recovery_side;
    double recovery_until;
    int movement_initialized;
    float strafe_direction;
    double next_strafe_time;
    double next_jump_time;
    double retreat_until;
    double alert_until;
    float alert_yaw;
    float last_health;

    pb_vec3_t stuck_position;
    double next_stuck_time;
    double last_update_time;
    int stuck_count;
    uint32_t unreachable_id[PB_UNREACHABLE_COUNT];
    double unreachable_until[PB_UNREACHABLE_COUNT];

    pb_command_t last_command;
};

static float pb_clampf(float value, float minimum, float maximum)
{
    if (value < minimum) return minimum;
    if (value > maximum) return maximum;
    return value;
}

static float pb_approach(float current, float target, float maximum_change)
{
    float delta = target - current;
    if (delta > maximum_change) delta = maximum_change;
    if (delta < -maximum_change) delta = -maximum_change;
    return current + delta;
}

static pb_vec3_t pb_v3(float x, float y, float z)
{
    pb_vec3_t value;
    value.x = x;
    value.y = y;
    value.z = z;
    return value;
}

static pb_vec3_t pb_add(pb_vec3_t a, pb_vec3_t b)
{
    return pb_v3(a.x + b.x, a.y + b.y, a.z + b.z);
}

static pb_vec3_t pb_sub(pb_vec3_t a, pb_vec3_t b)
{
    return pb_v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static pb_vec3_t pb_scale(pb_vec3_t value, float scale)
{
    return pb_v3(value.x * scale, value.y * scale, value.z * scale);
}

static float pb_dot(pb_vec3_t a, pb_vec3_t b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static float pb_length_squared(pb_vec3_t value)
{
    return pb_dot(value, value);
}

static float pb_length(pb_vec3_t value)
{
    return sqrtf(pb_length_squared(value));
}

static float pb_distance(pb_vec3_t a, pb_vec3_t b)
{
    return pb_length(pb_sub(a, b));
}

static pb_vec3_t pb_normalize(pb_vec3_t value)
{
    float length = pb_length(value);
    return length > 0.0001f ? pb_scale(value, 1.0f / length) : pb_v3(0, 0, 0);
}

static float pb_normalize_angle(float angle)
{
    while (angle >= 360.0f) angle -= 360.0f;
    while (angle < 0.0f) angle += 360.0f;
    return angle;
}

static float pb_angle_delta(float target, float current)
{
    float delta = pb_normalize_angle(target) - pb_normalize_angle(current);
    if (delta > 180.0f) delta -= 360.0f;
    if (delta < -180.0f) delta += 360.0f;
    return delta;
}

static float pb_approach_angle(float current, float target, float maximum)
{
    float delta = pb_clampf(pb_angle_delta(target, current), -maximum, maximum);
    return pb_normalize_angle(current + delta);
}

static float pb_yaw_to(pb_vec3_t from, pb_vec3_t to)
{
    return atan2f(to.y - from.y, to.x - from.x) * 180.0f / PB_PI;
}

static uint32_t pb_random_u32(pb_bot_t *bot)
{
    uint32_t value = bot->rng ? bot->rng : UINT32_C(0xA341316C);
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    bot->rng = value;
    return value;
}

static float pb_random(pb_bot_t *bot)
{
    return (float)(pb_random_u32(bot) & UINT32_C(0x00ffffff)) / 16777215.0f;
}

static float pb_crandom(pb_bot_t *bot)
{
    return pb_random(bot) * 2.0f - 1.0f;
}

static void pb_log(pb_bot_t *bot, const char *message)
{
    if (bot->config.debug_logging && bot->config.log)
        bot->config.log(bot->config.log_user, message);
}

static pb_trace_result_t pb_trace(const pb_world_t *world, pb_vec3_t start,
                                  pb_vec3_t end, float radius, float height,
                                  uint32_t mask)
{
    pb_trace_result_t result;
    if (world->trace)
        return world->trace(world->trace_user, start, end, radius, height, mask);
    memset(&result, 0, sizeof(result));
    result.fraction = 1.0f;
    result.end_position = end;
    result.hit_entity_id = PB_INVALID_ID;
    return result;
}

static const pb_entity_t *pb_find_entity(const pb_world_t *world, uint32_t id)
{
    size_t i;
    if (id == PB_INVALID_ID) return NULL;
    for (i = 0; i < world->entity_count; ++i)
        if (world->entities[i].id == id)
            return &world->entities[i];
    return NULL;
}

static const pb_weapon_t *pb_find_weapon(const pb_self_t *self, uint32_t id)
{
    size_t i;
    for (i = 0; i < self->weapon_count; ++i)
        if (self->weapons[i].id == id)
            return &self->weapons[i];
    return NULL;
}

static int pb_entity_alive(const pb_entity_t *entity)
{
    return entity && entity->kind == PB_ENTITY_ACTOR &&
           (entity->flags & PB_ENTITY_ALIVE) && entity->health > 0.0f;
}

static int pb_visible(const pb_world_t *world, const pb_self_t *self,
                      const pb_entity_t *entity)
{
    pb_trace_result_t trace;
    pb_vec3_t start, end;
    if (!entity || (entity->flags & PB_ENTITY_HIDDEN)) return 0;
    start = self->position;
    start.z += self->eye_height;
    end = entity->position;
    end.z += entity->height * 0.6f;
    trace = pb_trace(world, start, end, 0.0f, 0.0f,
                     PB_CONTENTS_SOLID | PB_CONTENTS_HAZARD);
    return trace.fraction >= 0.999f || trace.hit_entity_id == entity->id;
}

static int pb_positions_reachable(const pb_world_t *world, const pb_self_t *self,
                                  pb_vec3_t from, pb_vec3_t to)
{
    pb_trace_result_t trace = pb_trace(world, from, to,
                                       self->radius, self->standing_height,
                                       PB_CONTENTS_SOLID | PB_CONTENTS_HAZARD);
    return !trace.starts_solid && trace.fraction >= 0.999f &&
           !(trace.contents & PB_CONTENTS_HAZARD);
}

static int pb_directly_reachable(const pb_world_t *world, const pb_self_t *self,
                                 pb_vec3_t position)
{
    return pb_positions_reachable(world, self, self->position, position);
}

static float pb_projectile_path_distance(const pb_entity_t *projectile,
                                         pb_vec3_t position)
{
    pb_vec3_t offset = pb_sub(position, projectile->position);
    float speed_squared = pb_length_squared(projectile->velocity);
    float time;
    if (speed_squared < 1.0f) return pb_length(offset);
    time = pb_clampf(pb_dot(offset, projectile->velocity) / speed_squared,
                     0.0f, 1.35f);
    return pb_distance(position, pb_add(projectile->position,
                       pb_scale(projectile->velocity, time)));
}

/* A compact, frame-local influence map. Values are nonnegative so they can
   safely be added to A* edge costs without invalidating its heuristic. */
static float pb_position_danger(const pb_bot_t *bot, const pb_world_t *world,
                                const pb_self_t *self, pb_vec3_t position)
{
    float danger = 0.0f;
    size_t i;
    for (i = 0; i < world->entity_count; ++i) {
        const pb_entity_t *entity = &world->entities[i];
        float distance, radius, contribution;
        if (entity->relationship != PB_RELATION_HOSTILE || entity->id == self->id)
            continue;
        if (entity->kind == PB_ENTITY_ACTOR) {
            /* Only the acquired/memorized actor contributes. This avoids using
               host snapshot data for opponents the bot has never perceived. */
            if (entity->id != bot->target_id) continue;
            if (!pb_entity_alive(entity) || (entity->flags & PB_ENTITY_HIDDEN)) continue;
            radius = (entity->flags & PB_ENTITY_DANGEROUS) ? 1000.0f : 760.0f;
            distance = pb_distance(position, entity->position) -
                       (self->radius + entity->radius);
            contribution = 1.0f - pb_clampf(distance / radius, 0.0f, 1.0f);
            if (entity->flags & PB_ENTITY_DANGEROUS) contribution *= 1.45f;
            if (entity->flags & PB_ENTITY_INVULNERABLE) contribution *= 1.75f;
            danger += contribution;
        } else if (entity->kind == PB_ENTITY_PROJECTILE) {
            radius = entity->danger_radius > 0.0f ? entity->danger_radius : 280.0f;
            distance = pb_projectile_path_distance(entity, position) - self->radius;
            if (distance < radius) {
                contribution = 1.0f - pb_clampf(distance / radius, 0.0f, 1.0f);
                danger += contribution * 2.35f;
            }
        }
    }
    return danger;
}

static int pb_is_unreachable(pb_bot_t *bot, uint32_t id, double now)
{
    size_t i;
    if (id == PB_INVALID_ID) return 0;
    for (i = 0; i < PB_UNREACHABLE_COUNT; ++i) {
        if (bot->unreachable_until[i] <= now) {
            bot->unreachable_id[i] = PB_INVALID_ID;
            bot->unreachable_until[i] = 0.0;
        }
        if (bot->unreachable_id[i] == id) return 1;
    }
    return 0;
}

static void pb_remember_unreachable(pb_bot_t *bot, uint32_t id,
                                    double now, float seconds)
{
    size_t i, best = 0;
    double oldest = bot->unreachable_until[0];
    if (id == PB_INVALID_ID) return;
    for (i = 0; i < PB_UNREACHABLE_COUNT; ++i) {
        if (bot->unreachable_id[i] == id ||
            bot->unreachable_id[i] == PB_INVALID_ID ||
            bot->unreachable_until[i] <= now) {
            best = i;
            break;
        }
        if (bot->unreachable_until[i] < oldest) {
            oldest = bot->unreachable_until[i];
            best = i;
        }
    }
    bot->unreachable_id[best] = id;
    bot->unreachable_until[best] = now + seconds * (0.9 + 0.2 * pb_random(bot));
}

static void pb_forget_unreachable(pb_bot_t *bot, uint32_t id)
{
    size_t i;
    for (i = 0; i < PB_UNREACHABLE_COUNT; ++i) {
        if (bot->unreachable_id[i] == id) {
            bot->unreachable_id[i] = PB_INVALID_ID;
            bot->unreachable_until[i] = 0.0;
        }
    }
}

pb_config_t pb_default_config(void)
{
    pb_config_t config;
    memset(&config, 0, sizeof(config));
    config.skill = 5;
    config.seed = UINT32_C(0xC0FFEE01);
    config.maximum_nav_nodes = 2048;
    config.maximum_nav_links = 8;
    config.movement_speed = 300.0f;
    return config;
}

pb_bot_t *pb_bot_create(const pb_config_t *provided)
{
    pb_config_t config = provided ? *provided : pb_default_config();
    pb_bot_t *bot;
    size_t link_capacity;

    if (config.skill < 1) config.skill = 1;
    if (config.skill > 10) config.skill = 10;
    if (!config.maximum_nav_nodes) config.maximum_nav_nodes = 2048;
    if (!config.maximum_nav_links) config.maximum_nav_links = 8;
    if (config.maximum_nav_nodes > UINT32_MAX ||
        config.maximum_nav_links > SIZE_MAX / config.maximum_nav_nodes ||
        config.maximum_nav_nodes > SIZE_MAX / sizeof(pb_nav_node_t) ||
        config.maximum_nav_nodes > SIZE_MAX / sizeof(float) ||
        config.maximum_nav_nodes > SIZE_MAX / sizeof(int32_t) ||
        config.maximum_nav_nodes > SIZE_MAX / sizeof(uint32_t))
        return NULL;
    if (config.movement_speed <= 0.0f) config.movement_speed = 300.0f;
    link_capacity = config.maximum_nav_nodes * config.maximum_nav_links;
    if (link_capacity > SIZE_MAX / sizeof(uint32_t) ||
        link_capacity > SIZE_MAX / sizeof(float)) return NULL;

    bot = (pb_bot_t *)calloc(1, sizeof(*bot));
    if (!bot) return NULL;
    bot->config = config;
    bot->node_capacity = config.maximum_nav_nodes;
    bot->links_per_node = config.maximum_nav_links;
    bot->nodes = (pb_nav_node_t *)calloc(bot->node_capacity, sizeof(*bot->nodes));
    bot->links = (uint32_t *)malloc(link_capacity * sizeof(*bot->links));
    bot->link_costs = (float *)malloc(link_capacity * sizeof(*bot->link_costs));
    bot->route_cost = (float *)malloc(bot->node_capacity * sizeof(*bot->route_cost));
    bot->route_previous = (int32_t *)malloc(bot->node_capacity * sizeof(*bot->route_previous));
    bot->route_closed = (uint8_t *)malloc(bot->node_capacity * sizeof(*bot->route_closed));
    bot->heap = (uint32_t *)malloc(bot->node_capacity * sizeof(*bot->heap));
    bot->heap_position = (int32_t *)malloc(bot->node_capacity * sizeof(*bot->heap_position));
    bot->route = (uint32_t *)malloc(bot->node_capacity * sizeof(*bot->route));
    if (!bot->nodes || !bot->links || !bot->link_costs || !bot->route_cost ||
        !bot->route_previous || !bot->route_closed || !bot->heap ||
        !bot->heap_position || !bot->route) {
        pb_bot_destroy(bot);
        return NULL;
    }
    memset(bot->links, 0xff, link_capacity * sizeof(*bot->links));
    pb_bot_reset(bot, config.seed);
    return bot;
}

void pb_bot_destroy(pb_bot_t *bot)
{
    if (!bot) return;
    free(bot->nodes);
    free(bot->links);
    free(bot->link_costs);
    free(bot->route_cost);
    free(bot->route_previous);
    free(bot->route_closed);
    free(bot->heap);
    free(bot->heap_position);
    free(bot->route);
    free(bot);
}

void pb_bot_reset(pb_bot_t *bot, uint32_t seed)
{
    size_t i;
    if (!bot) return;
    bot->rng = seed ? seed : UINT32_C(0xC0FFEE01);
    bot->target_id = PB_INVALID_ID;
    bot->pickup_id = PB_INVALID_ID;
    bot->route_goal = PB_INVALID_INDEX;
    bot->route_count = 0;
    bot->route_position = 0;
    bot->next_route_time = 0.0;
    bot->next_roam_time = 0.0;
    bot->target_memory_until = 0.0;
    bot->next_enemy_scan = 0.0;
    bot->target_acquired_time = 0.0;
    bot->next_aim_error_time = 0.0;
    bot->next_shot_time = 0.0;
    bot->fire_until_time = 0.0;
    bot->fire_pause_until = 0.0;
    bot->next_weapon_time = 0.0;
    bot->next_powerup_time = 0.0;
    bot->next_strafe_time = 0.0;
    bot->next_jump_time = 0.0;
    bot->retreat_until = 0.0;
    bot->alert_until = 0.0;
    bot->next_stuck_time = 0.0;
    bot->last_update_time = 0.0;
    bot->stuck_count = 0;
    bot->last_health = -1.0f;
    bot->view_yaw = 0.0f;
    bot->view_pitch = 0.0f;
    bot->aim_error_yaw = 0.0f;
    bot->aim_error_pitch = 0.0f;
    bot->alert_yaw = 0.0f;
    bot->tactic = PB_TACTIC_ROAM;
    bot->local_danger = 0.0f;
    bot->tactic_commit_until = 0.0;
    bot->objective_commit_until = 0.0;
    bot->evasion_target_until = 0.0;
    bot->projectile_avoid_side = 0.0f;
    bot->projectile_avoid_until = 0.0;
    bot->recovery_forward = 0.0f;
    bot->recovery_side = 0.0f;
    bot->recovery_until = 0.0;
    bot->movement_initialized = 0;
    bot->last_sighting = pb_v3(0.0f, 0.0f, 0.0f);
    bot->evasion_target = pb_v3(0.0f, 0.0f, 0.0f);
    bot->tracked_velocity = pb_v3(0.0f, 0.0f, 0.0f);
    bot->stuck_position = pb_v3(0.0f, 0.0f, 0.0f);
    bot->aggression = 0.28f + 0.50f * pb_random(bot);
    bot->lead_scale = 0.91f + 0.18f * pb_random(bot);
    bot->strafe_direction = pb_random(bot) < 0.5f ? -1.0f : 1.0f;
    memset(&bot->last_command, 0, sizeof(bot->last_command));
    bot->last_command.selected_weapon_id = PB_INVALID_ID;
    bot->last_command.focus_entity_id = PB_INVALID_ID;
    for (i = 0; i < PB_UNREACHABLE_COUNT; ++i) {
        bot->unreachable_id[i] = PB_INVALID_ID;
        bot->unreachable_until[i] = 0.0;
    }
}

uint32_t pb_bot_nav_add_node(pb_bot_t *bot, pb_vec3_t position, uint32_t flags)
{
    pb_nav_node_t *node;
    size_t offset;
    if (!bot || bot->node_count >= bot->node_capacity) return PB_INVALID_INDEX;
    node = &bot->nodes[bot->node_count];
    node->position = position;
    node->flags = flags;
    node->link_count = 0;
    offset = bot->node_count * bot->links_per_node;
    memset(bot->links + offset, 0xff, bot->links_per_node * sizeof(*bot->links));
    return (uint32_t)bot->node_count++;
}

static int pb_nav_link_one_way(pb_bot_t *bot, uint32_t from, uint32_t to, float cost)
{
    pb_nav_node_t *node;
    size_t i, offset;
    if (from >= bot->node_count || to >= bot->node_count || from == to) return 0;
    node = &bot->nodes[from];
    offset = (size_t)from * bot->links_per_node;
    for (i = 0; i < node->link_count; ++i)
        if (bot->links[offset + i] == to) return 1;
    if (node->link_count >= bot->links_per_node) return 0;
    if (cost <= 0.0f) cost = pb_distance(node->position, bot->nodes[to].position);
    bot->links[offset + node->link_count] = to;
    bot->link_costs[offset + node->link_count] = cost;
    ++node->link_count;
    return 1;
}

static int pb_nav_can_link(const pb_bot_t *bot, uint32_t from, uint32_t to)
{
    const pb_nav_node_t *node;
    size_t i, offset;
    if (from >= bot->node_count || to >= bot->node_count || from == to) return 0;
    node = &bot->nodes[from];
    offset = (size_t)from * bot->links_per_node;
    for (i = 0; i < node->link_count; ++i)
        if (bot->links[offset + i] == to) return 1;
    return node->link_count < bot->links_per_node;
}

int pb_bot_nav_link(pb_bot_t *bot, uint32_t first, uint32_t second,
                    float cost, int bidirectional)
{
    if (!bot || !pb_nav_can_link(bot, first, second) ||
        (bidirectional && !pb_nav_can_link(bot, second, first))) return 0;
    if (!pb_nav_link_one_way(bot, first, second, cost)) return 0;
    if (bidirectional && !pb_nav_link_one_way(bot, second, first, cost)) return 0;
    return 1;
}

void pb_bot_nav_clear(pb_bot_t *bot)
{
    if (!bot) return;
    bot->node_count = 0;
    bot->route_count = 0;
    bot->route_position = 0;
    bot->route_goal = PB_INVALID_INDEX;
}

static uint32_t pb_closest_node(pb_bot_t *bot, const pb_world_t *world,
                                const pb_self_t *self, pb_vec3_t position)
{
    uint32_t best = PB_INVALID_INDEX, fallback = PB_INVALID_INDEX;
    float best_distance = FLT_MAX, fallback_distance = FLT_MAX, distance;
    size_t i;
    for (i = 0; i < bot->node_count; ++i) {
        distance = pb_length_squared(pb_sub(position, bot->nodes[i].position));
        if (distance < fallback_distance) {
            fallback = (uint32_t)i;
            fallback_distance = distance;
        }
        if (distance < best_distance &&
            pb_positions_reachable(world, self, position, bot->nodes[i].position)) {
            best = (uint32_t)i;
            best_distance = distance;
        }
    }
    return best != PB_INVALID_INDEX ? best : fallback;
}

static float pb_heap_priority(pb_bot_t *bot, uint32_t node, uint32_t goal)
{
    return bot->route_cost[node] +
           pb_distance(bot->nodes[node].position, bot->nodes[goal].position) *
           bot->route_heuristic_scale;
}

static float pb_route_heuristic_scale(const pb_bot_t *bot)
{
    float scale = 1.0f;
    size_t i, j, offset;
    for (i = 0; i < bot->node_count; ++i) {
        offset = i * bot->links_per_node;
        for (j = 0; j < bot->nodes[i].link_count; ++j) {
            uint32_t linked = bot->links[offset + j];
            float distance, ratio;
            if (linked >= bot->node_count) continue;
            distance = pb_distance(bot->nodes[i].position, bot->nodes[linked].position);
            if (distance <= 0.001f) continue;
            ratio = bot->link_costs[offset + j] / distance;
            if (ratio < scale) scale = ratio;
        }
    }
    return pb_clampf(scale, 0.0f, 1.0f);
}

static void pb_heap_swap(pb_bot_t *bot, size_t a, size_t b)
{
    uint32_t temporary = bot->heap[a];
    bot->heap[a] = bot->heap[b];
    bot->heap[b] = temporary;
    bot->heap_position[bot->heap[a]] = (int32_t)a;
    bot->heap_position[bot->heap[b]] = (int32_t)b;
}

static void pb_heap_update(pb_bot_t *bot, uint32_t node, uint32_t goal)
{
    size_t index, parent;
    int32_t existing = bot->heap_position[node];
    if (existing < 0) {
        index = bot->heap_count++;
        bot->heap[index] = node;
        bot->heap_position[node] = (int32_t)index;
    } else {
        index = (size_t)existing;
    }
    while (index > 0) {
        parent = (index - 1) / 2;
        if (pb_heap_priority(bot, bot->heap[parent], goal) <=
            pb_heap_priority(bot, bot->heap[index], goal)) break;
        pb_heap_swap(bot, parent, index);
        index = parent;
    }
}

static uint32_t pb_heap_pop(pb_bot_t *bot, uint32_t goal)
{
    uint32_t result;
    size_t index = 0, left, right, best;
    if (!bot->heap_count) return PB_INVALID_INDEX;
    result = bot->heap[0];
    bot->heap_position[result] = -1;
    --bot->heap_count;
    if (!bot->heap_count) return result;
    bot->heap[0] = bot->heap[bot->heap_count];
    bot->heap_position[bot->heap[0]] = 0;
    for (;;) {
        left = index * 2 + 1;
        right = left + 1;
        best = index;
        if (left < bot->heap_count &&
            pb_heap_priority(bot, bot->heap[left], goal) <
            pb_heap_priority(bot, bot->heap[best], goal)) best = left;
        if (right < bot->heap_count &&
            pb_heap_priority(bot, bot->heap[right], goal) <
            pb_heap_priority(bot, bot->heap[best], goal)) best = right;
        if (best == index) break;
        pb_heap_swap(bot, index, best);
        index = best;
    }
    return result;
}

static int pb_find_route(pb_bot_t *bot, const pb_world_t *world,
                         const pb_self_t *self, pb_vec3_t destination)
{
    uint32_t start, goal, current, next;
    uint32_t *reverse;
    size_t i, j, offset, reverse_count = 0;
    float candidate, edge_cost, danger_scale, health_ratio;

    bot->route_count = 0;
    bot->route_position = 0;
    if (!bot->node_count) return 0;
    start = pb_closest_node(bot, world, self, self->position);
    goal = pb_closest_node(bot, world, self, destination);
    bot->route_goal = goal;
    if (start == PB_INVALID_INDEX || goal == PB_INVALID_INDEX || start == goal) return 0;
    for (i = 0; i < bot->node_count; ++i) {
        bot->route_cost[i] = FLT_MAX;
        bot->route_previous[i] = -1;
        bot->route_closed[i] = 0;
        bot->heap_position[i] = -1;
    }
    bot->heap_count = 0;
    bot->route_heuristic_scale = pb_route_heuristic_scale(bot);
    health_ratio = self->maximum_health > 0.0f ?
                   pb_clampf(self->health / self->maximum_health, 0.0f, 1.0f) : 1.0f;
    danger_scale = 0.28f + (1.0f - health_ratio) * 1.25f +
                   (1.0f - bot->aggression) * 0.30f;
    if (world->time_seconds < bot->retreat_until) danger_scale += 0.65f;
    bot->route_cost[start] = 0.0f;
    pb_heap_update(bot, start, goal);

    while (bot->heap_count) {
        current = pb_heap_pop(bot, goal);
        if (current == goal) break;
        if (bot->route_closed[current]) continue;
        bot->route_closed[current] = 1;
        offset = (size_t)current * bot->links_per_node;
        for (j = 0; j < bot->nodes[current].link_count; ++j) {
            next = bot->links[offset + j];
            if (next >= bot->node_count || bot->route_closed[next]) continue;
            edge_cost = bot->link_costs[offset + j];
            candidate = bot->route_cost[current] + edge_cost *
                (1.0f + pb_position_danger(bot, world, self, bot->nodes[next].position) *
                 danger_scale);
            if (candidate < bot->route_cost[next]) {
                bot->route_cost[next] = candidate;
                bot->route_previous[next] = (int32_t)current;
                pb_heap_update(bot, next, goal);
            }
        }
    }
    if (bot->route_cost[goal] == FLT_MAX) return 0;
    reverse = bot->heap; /* Heap storage is scratch after search completion. */
    current = goal;
    while (reverse_count < bot->node_capacity) {
        reverse[reverse_count++] = current;
        if (current == start) break;
        if (bot->route_previous[current] < 0) return 0;
        current = (uint32_t)bot->route_previous[current];
    }
    if (!reverse_count || reverse[reverse_count - 1] != start) return 0;
    for (i = reverse_count - 1; i > 0; --i)
        bot->route[bot->route_count++] = reverse[i - 1];
    return bot->route_count > 0;
}

static int pb_route_target(pb_bot_t *bot, const pb_self_t *self, pb_vec3_t *target)
{
    uint32_t node;
    while (bot->route_position < bot->route_count) {
        node = bot->route[bot->route_position];
        if (node >= bot->node_count) {
            bot->route_count = 0;
            return 0;
        }
        if (pb_distance(self->position, bot->nodes[node].position) <= 32.0f) {
            ++bot->route_position;
            continue;
        }
        *target = bot->nodes[node].position;
        return 1;
    }
    return 0;
}

static void pb_remove_link_one_way(pb_bot_t *bot, uint32_t from, uint32_t to)
{
    size_t i, offset;
    pb_nav_node_t *node;
    if (from >= bot->node_count || to >= bot->node_count) return;
    node = &bot->nodes[from];
    offset = (size_t)from * bot->links_per_node;
    for (i = 0; i < node->link_count; ++i) {
        if (bot->links[offset + i] != to) continue;
        for (; i + 1 < node->link_count; ++i) {
            bot->links[offset + i] = bot->links[offset + i + 1];
            bot->link_costs[offset + i] = bot->link_costs[offset + i + 1];
        }
        --node->link_count;
        bot->links[offset + node->link_count] = PB_INVALID_INDEX;
        return;
    }
}

static void pb_learn_route_failure(pb_bot_t *bot, const pb_self_t *self)
{
    uint32_t from, to;
    uint32_t protected_flags = PB_NAV_ELEVATOR | PB_NAV_TELEPORT | PB_NAV_DOOR |
                               PB_NAV_BUTTON | PB_NAV_LADDER;
    char message[128];
    if (bot->route_position >= bot->route_count) return;
    to = bot->route[bot->route_position];
    from = bot->route_position ? bot->route[bot->route_position - 1] : PB_INVALID_INDEX;
    if (from == PB_INVALID_INDEX || from == to || from >= bot->node_count ||
        to >= bot->node_count) return;
    if ((bot->nodes[from].flags | bot->nodes[to].flags) & protected_flags) return;
    pb_remove_link_one_way(bot, from, to);
    pb_remove_link_one_way(bot, to, from);
    snprintf(message, sizeof(message), "Purge Bot removed failed route link %u <-> %u", from, to);
    pb_log(bot, message);
    (void)self;
}

static const pb_entity_t *pb_find_enemy(pb_bot_t *bot, const pb_world_t *world,
                                        const pb_self_t *self)
{
    const pb_entity_t *old = pb_find_entity(world, bot->target_id);
    const pb_entity_t *best = NULL;
    float score, best_score = FLT_MAX, distance, facing;
    size_t i;
    double now = world->time_seconds;

    if (old && pb_entity_alive(old) && old->relationship == PB_RELATION_HOSTILE &&
        pb_visible(world, self, old)) {
        pb_forget_unreachable(bot, old->id);
        bot->last_sighting = old->position;
        bot->target_memory_until = now +
            (bot->config.memory_seconds > 0.0f ? bot->config.memory_seconds :
             2.0 + 0.35 * bot->config.skill);
    }
    if (now < bot->next_enemy_scan)
        return old && pb_entity_alive(old) && old->relationship == PB_RELATION_HOSTILE &&
               now < bot->target_memory_until && !pb_is_unreachable(bot, old->id, now) ? old : NULL;

    bot->next_enemy_scan = now + 1.25 - 0.09 * bot->config.skill;
    for (i = 0; i < world->entity_count; ++i) {
        const pb_entity_t *candidate = &world->entities[i];
        if (!pb_entity_alive(candidate) || candidate->relationship != PB_RELATION_HOSTILE ||
            candidate->id == self->id || pb_is_unreachable(bot, candidate->id, now) ||
            !pb_visible(world, self, candidate)) continue;
        distance = pb_distance(self->position, candidate->position);
        score = distance;
        if (candidate->id == bot->target_id) score *= 0.72f;
        facing = fabsf(pb_angle_delta(pb_yaw_to(self->position, candidate->position), bot->view_yaw));
        if (facing > 75.0f) score *= 1.2f;
        if (candidate->flags & PB_ENTITY_INVULNERABLE) score *= 2.4f;
        else if (candidate->flags & PB_ENTITY_DANGEROUS) score *= 0.82f;
        if (candidate->maximum_health > 0.0f &&
            candidate->health < candidate->maximum_health / 3.0f) score *= 0.88f;
        if (score < best_score) {
            best = candidate;
            best_score = score;
        }
    }
    if (best) {
        if (best->id != bot->target_id) {
            bot->target_acquired_time = now;
            bot->next_shot_time = now +
                (0.08 + 0.055 * (10 - bot->config.skill)) *
                (0.85 + 0.3 * pb_random(bot));
            bot->fire_until_time = 0.0;
            bot->fire_pause_until = bot->next_shot_time;
            bot->tracked_velocity = best->velocity;
        }
        bot->target_id = best->id;
        bot->last_sighting = best->position;
        bot->target_memory_until = now +
            (bot->config.memory_seconds > 0.0f ? bot->config.memory_seconds :
             2.0 + 0.35 * bot->config.skill);
        return best;
    }
    if (old && pb_entity_alive(old) && old->relationship == PB_RELATION_HOSTILE &&
        now < bot->target_memory_until && !pb_is_unreachable(bot, old->id, now)) return old;
    bot->target_id = PB_INVALID_ID;
    return NULL;
}

static float pb_item_utility(const pb_self_t *self, const pb_entity_t *item)
{
    float value = item->value > 0.0f ? item->value : 1.0f;
    float health_ratio = self->maximum_health > 0.0f ?
                         self->health / self->maximum_health : 1.0f;
    switch (item->item_kind) {
    case PB_ITEM_HEALTH: return health_ratio >= 1.0f ? -1.0f : value * (1.2f - health_ratio) * 5.0f;
    case PB_ITEM_ARMOR: return value * (self->armor < 50.0f ? 2.5f : 0.6f);
    case PB_ITEM_AMMO: return value * 1.4f;
    case PB_ITEM_WEAPON: return value * 2.2f;
    case PB_ITEM_POWERUP: return value * 4.0f;
    case PB_ITEM_OBJECTIVE: return value * 5.0f;
    default: return -1.0f;
    }
}

static const pb_entity_t *pb_find_pickup(pb_bot_t *bot, const pb_world_t *world,
                                         const pb_self_t *self, int urgent)
{
    const pb_entity_t *best = NULL;
    float utility, distance, score, best_score = FLT_MAX;
    float urgent_range = 125.0f + 22.0f * bot->config.skill;
    size_t i;
    for (i = 0; i < world->entity_count; ++i) {
        const pb_entity_t *item = &world->entities[i];
        if (item->kind != PB_ENTITY_ITEM || pb_is_unreachable(bot, item->id, world->time_seconds))
            continue;
        utility = pb_item_utility(self, item);
        if (utility <= 0.0f) continue;
        distance = pb_distance(self->position, item->position);
        if (urgent) {
            if (distance > urgent_range || !pb_directly_reachable(world, self, item->position)) continue;
            if (item->item_kind != PB_ITEM_HEALTH && item->item_kind != PB_ITEM_ARMOR &&
                item->item_kind != PB_ITEM_POWERUP) continue;
        }
        score = distance / utility;
        if (score < best_score) {
            best = item;
            best_score = score;
        }
    }
    return best;
}

static float pb_weapon_score(const pb_weapon_t *weapon, float distance)
{
    float score, spread;
    if (!weapon || weapon->ammo_per_shot < 0 ||
        (weapon->ammo >= 0 && weapon->ammo < weapon->ammo_per_shot))
        return -FLT_MAX;
    score = weapon->utility;
    if (score <= 0.0f) score = 50.0f;
    if (distance < weapon->minimum_range) score -= (weapon->minimum_range - distance) * 0.35f;
    if (weapon->maximum_range > 0.0f && distance > weapon->maximum_range)
        score -= (distance - weapon->maximum_range) * 0.08f;
    spread = fabsf(distance - weapon->ideal_range);
    score -= spread * (weapon->style == PB_WEAPON_MELEE ? 0.18f : 0.035f);
    if ((weapon->flags & PB_WEAPON_SPLASH) && distance < weapon->splash_radius * 1.25f)
        score -= 100.0f;
    return score;
}

static const pb_weapon_t *pb_choose_weapon(pb_bot_t *bot, const pb_world_t *world,
                                           const pb_self_t *self, float distance)
{
    const pb_weapon_t *best = NULL, *current;
    float score, best_score = -FLT_MAX, current_score;
    size_t i;
    current = pb_find_weapon(self, self->active_weapon_id);
    for (i = 0; i < self->weapon_count; ++i) {
        score = pb_weapon_score(&self->weapons[i], distance);
        if (score > best_score) {
            best = &self->weapons[i];
            best_score = score;
        }
    }
    current_score = pb_weapon_score(current, distance);
    if (current && (distance < 0.0f || best_score < current_score + 10.0f)) best = current;
    if (world->time_seconds < bot->next_weapon_time || self->weapon_busy) return current ? current : best;
    bot->next_weapon_time = world->time_seconds + 0.65 + 0.35 * pb_random(bot);
    return best;
}

static void pb_consider_tactic(const pb_bot_t *bot, pb_tactical_choice_t *choice,
                               pb_tactic_t tactic, float score,
                               const pb_entity_t *pickup)
{
    if (tactic == bot->tactic)
        score += bot->last_update_time < bot->tactic_commit_until ? 28.0f : 7.0f;
    if (score > choice->score) {
        choice->tactic = tactic;
        choice->pickup = pickup;
        choice->score = score;
    }
}

static pb_tactical_choice_t pb_choose_tactic(pb_bot_t *bot,
                                              const pb_world_t *world,
                                              const pb_self_t *self,
                                              const pb_entity_t *enemy,
                                              int enemy_visible,
                                              const pb_weapon_t *weapon,
                                              float distance)
{
    pb_tactical_choice_t choice;
    const pb_entity_t *urgent_pickup;
    const pb_entity_t *pickup;
    const pb_entity_t *committed_pickup;
    float maximum = self->maximum_health > 0.0f ? self->maximum_health : 100.0f;
    float health_ratio = pb_clampf(self->health / maximum, 0.0f, 1.0f);
    float threat = bot->local_danger;
    float score, utility, pickup_distance;
    int weapon_ready = weapon && pb_weapon_score(weapon, distance) > -FLT_MAX * 0.5f;

    choice.tactic = PB_TACTIC_ROAM;
    choice.pickup = NULL;
    choice.score = -FLT_MAX;
    pb_consider_tactic(bot, &choice, PB_TACTIC_ROAM, 8.0f, NULL);

    urgent_pickup = pb_find_pickup(bot, world, self, 1);
    pickup = pb_find_pickup(bot, world, self, 0);
    committed_pickup = pb_find_entity(world, bot->pickup_id);
    if (world->time_seconds < bot->objective_commit_until && committed_pickup &&
        committed_pickup->kind == PB_ENTITY_ITEM &&
        pb_item_utility(self, committed_pickup) > 0.0f &&
        !pb_is_unreachable(bot, committed_pickup->id, world->time_seconds)) {
        if (bot->tactic == PB_TACTIC_RECOVER &&
            (committed_pickup->item_kind == PB_ITEM_HEALTH ||
             committed_pickup->item_kind == PB_ITEM_ARMOR ||
             committed_pickup->item_kind == PB_ITEM_POWERUP) &&
            pb_directly_reachable(world, self, committed_pickup->position))
            urgent_pickup = committed_pickup;
        if (bot->tactic == PB_TACTIC_SCAVENGE) pickup = committed_pickup;
    }

    if (enemy_visible) {
        score = 48.0f + health_ratio * 48.0f + bot->aggression * 24.0f +
                1.5f * bot->config.skill + (weapon_ready ? 10.0f : -22.0f) -
                threat * 18.0f;
        if (self->was_damaged) score -= 8.0f;
        if (enemy->flags & PB_ENTITY_DANGEROUS) score -= 18.0f;
        if (enemy->flags & PB_ENTITY_INVULNERABLE) score -= 62.0f;
        pb_consider_tactic(bot, &choice, PB_TACTIC_ENGAGE, score, NULL);
    } else if (enemy && world->time_seconds < bot->target_memory_until) {
        score = 30.0f + health_ratio * 24.0f + bot->aggression * 22.0f -
                threat * 11.0f;
        pb_consider_tactic(bot, &choice, PB_TACTIC_PURSUE, score, NULL);
    }

    if (urgent_pickup) {
        utility = pb_item_utility(self, urgent_pickup);
        pickup_distance = pb_distance(self->position, urgent_pickup->position);
        score = 28.0f + (1.0f - health_ratio) * 118.0f +
                pb_clampf(utility * 0.12f, 0.0f, 42.0f) -
                pb_clampf(pickup_distance * 0.025f, 0.0f, 24.0f) +
                threat * 8.0f;
        if (urgent_pickup->item_kind == PB_ITEM_ARMOR && self->armor < 25.0f)
            score += 16.0f;
        if (urgent_pickup->item_kind == PB_ITEM_POWERUP) score += 12.0f;
        pb_consider_tactic(bot, &choice, PB_TACTIC_RECOVER, score, urgent_pickup);
    }

    if (pickup && !enemy_visible) {
        utility = pb_item_utility(self, pickup);
        pickup_distance = pb_distance(self->position, pickup->position);
        score = 17.0f + pb_clampf(utility * 0.10f, 0.0f, 38.0f) -
                pb_clampf(pickup_distance * 0.018f, 0.0f, 30.0f);
        pb_consider_tactic(bot, &choice, PB_TACTIC_SCAVENGE, score, pickup);
    }

    if (enemy) {
        score = 12.0f + (1.0f - health_ratio) * 92.0f + threat * 20.0f -
                bot->aggression * 18.0f;
        if (self->was_damaged) score += 18.0f;
        if (enemy->flags & PB_ENTITY_DANGEROUS) score += 22.0f;
        if (enemy->flags & PB_ENTITY_INVULNERABLE) score += 58.0f;
        if (world->time_seconds < bot->retreat_until) score += 48.0f;
        pb_consider_tactic(bot, &choice, PB_TACTIC_EVADE, score, NULL);
    }

    if (choice.tactic != bot->tactic) {
        bot->route_count = 0;
        bot->route_position = 0;
        bot->next_route_time = 0.0;
        bot->tactic_commit_until = world->time_seconds +
            (choice.tactic == PB_TACTIC_ENGAGE ? 0.42 :
             choice.tactic == PB_TACTIC_EVADE || choice.tactic == PB_TACTIC_RECOVER ? 0.58 :
             0.72);
    }
    bot->tactic = choice.tactic;
    return choice;
}

static void pb_aim(pb_bot_t *bot, const pb_world_t *world, const pb_self_t *self,
                   const pb_entity_t *target, const pb_weapon_t *weapon,
                   float *yaw, float *pitch)
{
    pb_vec3_t aim, delta;
    float distance, speed, lead_time, horizontal, skill_error, settle;
    bot->tracked_velocity = pb_add(pb_scale(bot->tracked_velocity, 0.58f),
                                   pb_scale(target->velocity, 0.42f));
    aim = target->position;
    aim.z += target->height * ((weapon && (weapon->flags & PB_WEAPON_SPLASH) &&
                                (target->flags & PB_ENTITY_GROUNDED)) ? 0.12f : 0.62f);
    distance = pb_distance(self->position, target->position);
    speed = weapon ? weapon->projectile_speed : 0.0f;
    lead_time = speed > 1.0f ? distance / speed : 0.0f;
    lead_time *= bot->lead_scale;
    lead_time += 0.08f * pb_crandom(bot) * (11 - bot->config.skill) * 0.1f;
    aim = pb_add(aim, pb_scale(bot->tracked_velocity, lead_time));
    delta = pb_sub(aim, self->position);
    delta.z -= self->eye_height;
    horizontal = sqrtf(delta.x * delta.x + delta.y * delta.y);
    *yaw = atan2f(delta.y, delta.x) * 180.0f / PB_PI;
    *pitch = -atan2f(delta.z, horizontal) * 180.0f / PB_PI;
    if (world->time_seconds >= bot->next_aim_error_time) {
        settle = (float)((world->time_seconds - bot->target_acquired_time) / 0.9);
        settle = pb_clampf(settle, 0.0f, 1.0f);
        skill_error = (0.18f + 0.42f * (10 - bot->config.skill)) *
                      (1.45f - 0.55f * settle);
        bot->aim_error_yaw = (pb_crandom(bot) + pb_crandom(bot)) * 0.5f * skill_error;
        bot->aim_error_pitch = (pb_crandom(bot) + pb_crandom(bot)) * 0.35f * skill_error;
        bot->next_aim_error_time = world->time_seconds +
            0.18 + 0.035 * (10 - bot->config.skill);
    }
    *yaw += bot->aim_error_yaw;
    *pitch += bot->aim_error_pitch;
}

static int pb_explosive_line_safe(const pb_world_t *world, const pb_self_t *self,
                                  const pb_entity_t *target, const pb_weapon_t *weapon,
                                  float yaw, float pitch)
{
    pb_trace_result_t trace;
    pb_vec3_t start, direction, end;
    float yr = yaw * PB_PI / 180.0f, pr = pitch * PB_PI / 180.0f;
    start = self->position;
    start.z += self->eye_height;
    direction = pb_v3(cosf(yr) * cosf(pr), sinf(yr) * cosf(pr), -sinf(pr));
    end = pb_add(start, pb_scale(direction, weapon->maximum_range > 0.0f ?
                                 weapon->maximum_range : 2048.0f));
    trace = pb_trace(world, start, end, 0.0f, 0.0f, PB_CONTENTS_SOLID);
    if (trace.hit_entity_id == target->id || trace.fraction >= 0.999f) return 1;
    return pb_distance(self->position, trace.end_position) > weapon->splash_radius * 1.3f &&
           pb_distance(target->position, trace.end_position) < weapon->splash_radius;
}

static int pb_should_fire(pb_bot_t *bot, const pb_world_t *world,
                          const pb_self_t *self, const pb_entity_t *target,
                          const pb_weapon_t *weapon, float distance,
                          float desired_yaw, float desired_pitch)
{
    float tolerance, yaw_error, pitch_error, duration, pause;
    double now = world->time_seconds;
    if (!weapon || now < bot->next_shot_time || weapon->ammo_per_shot < 0 ||
        (weapon->ammo >= 0 && weapon->ammo < weapon->ammo_per_shot))
        return 0;
    if ((weapon->flags & PB_WEAPON_SPLASH) &&
        (distance < weapon->minimum_range ||
         !pb_explosive_line_safe(world, self, target, weapon, desired_yaw, desired_pitch))) return 0;
    yaw_error = fabsf(pb_angle_delta(desired_yaw, bot->view_yaw));
    pitch_error = fabsf(desired_pitch - bot->view_pitch);
    tolerance = 10.5f - 0.72f * bot->config.skill;
    if (weapon->style == PB_WEAPON_HITSCAN && weapon->ideal_range > 500.0f) tolerance *= 0.62f;
    if (yaw_error > tolerance || pitch_error > tolerance * 0.8f) return 0;
    if (weapon->flags & PB_WEAPON_AUTOMATIC) {
        if (now < bot->fire_until_time) return 1;
        if (now < bot->fire_pause_until) return 0;
        duration = 0.35f + 0.035f * bot->config.skill +
                   0.35f * bot->aggression * pb_random(bot);
        pause = 0.08f + 0.035f * (10 - bot->config.skill) *
                (0.6f + pb_random(bot));
        bot->fire_until_time = now + duration;
        bot->fire_pause_until = bot->fire_until_time + pause;
        return 1;
    }
    bot->next_shot_time = now + (weapon->refire_seconds > 0.0f ?
                                  weapon->refire_seconds : 0.5f) +
                          0.02f * (10 - bot->config.skill) * pb_random(bot);
    return 1;
}

static void pb_move_toward(pb_bot_t *bot, const pb_self_t *self,
                           pb_vec3_t target, pb_command_t *command)
{
    float desired = pb_yaw_to(self->position, target);
    float radians = pb_angle_delta(desired, bot->view_yaw) * PB_PI / 180.0f;
    command->forward_move = cosf(radians) * 0.92f;
    command->side_move = -sinf(radians) * 0.92f;
}

static void pb_combat_move(pb_bot_t *bot, const pb_world_t *world,
                           const pb_weapon_t *weapon, float distance,
                           pb_command_t *command)
{
    float preferred = weapon && weapon->ideal_range > 0.0f ? weapon->ideal_range : 300.0f;
    float margin = preferred * (0.17f + 0.08f * (1.0f - bot->aggression));
    if (distance < preferred - margin) command->forward_move = -0.72f;
    else if (distance > preferred + margin) command->forward_move = 0.85f + 0.15f * bot->aggression;
    else command->forward_move = (bot->aggression - 0.5f) * 0.35f;
    if (weapon && (weapon->flags & PB_WEAPON_SPLASH) &&
        distance < weapon->splash_radius * 1.5f) command->forward_move = -1.0f;
    command->side_move = bot->strafe_direction * (0.72f + 0.2f * bot->aggression);
    if (world->time_seconds >= bot->next_strafe_time) {
        if (pb_random(bot) < 0.72f) bot->strafe_direction = -bot->strafe_direction;
        bot->next_strafe_time = world->time_seconds +
            (0.42 + 0.07 * (10 - bot->config.skill)) * (0.65 + 0.9 * pb_random(bot));
    }
}

static void pb_avoid_projectiles(pb_bot_t *bot, const pb_world_t *world,
                                 const pb_self_t *self, float view_yaw,
                                 pb_command_t *command)
{
    const pb_entity_t *projectile;
    pb_vec3_t relative, future, right, plus, minus;
    float speed_squared, approaching, time, radians, closest = FLT_MAX;
    float chosen_side = 0.0f, blend;
    int found = 0;
    size_t i;
    for (i = 0; i < world->entity_count; ++i) {
        float danger_radius;
        projectile = &world->entities[i];
        if (projectile->kind != PB_ENTITY_PROJECTILE ||
            projectile->relationship != PB_RELATION_HOSTILE) continue;
        relative = pb_sub(self->position, projectile->position);
        danger_radius = projectile->danger_radius > 0.0f ? projectile->danger_radius : 280.0f;
        if (pb_length_squared(relative) > danger_radius * danger_radius)
            continue;
        approaching = pb_dot(relative, projectile->velocity);
        speed_squared = pb_length_squared(projectile->velocity);
        if (approaching <= 0.0f || speed_squared < 1.0f) continue;
        time = pb_clampf(approaching / speed_squared, 0.0f, 0.55f);
        future = pb_add(projectile->position, pb_scale(projectile->velocity, time));
        radians = view_yaw * PB_PI / 180.0f;
        right = pb_v3(-sinf(radians), cosf(radians), 0.0f);
        plus = pb_add(self->position, pb_scale(right, 72.0f));
        minus = pb_sub(self->position, pb_scale(right, 72.0f));
        if (pb_length_squared(pb_sub(self->position, future)) < closest) {
            closest = pb_length_squared(pb_sub(self->position, future));
            chosen_side = pb_length_squared(pb_sub(plus, future)) >=
                          pb_length_squared(pb_sub(minus, future)) ? 1.0f : -1.0f;
            found = 1;
        }
    }
    if (found && (world->time_seconds >= bot->projectile_avoid_until ||
                  bot->projectile_avoid_side == 0.0f))
        bot->projectile_avoid_side = chosen_side;
    if (found)
        bot->projectile_avoid_until = world->time_seconds + 0.30;
    if (world->time_seconds >= bot->projectile_avoid_until) {
        bot->projectile_avoid_side = 0.0f;
        return;
    }
    blend = found ? 0.78f : 0.48f;
    command->side_move = command->side_move * (1.0f - blend) +
                         bot->projectile_avoid_side * blend;
}

static void pb_smooth_movement(pb_bot_t *bot, const pb_self_t *self,
                               float delta_seconds, pb_command_t *command)
{
    float target_forward = fabsf(command->forward_move) < 0.045f ?
                           0.0f : command->forward_move;
    float target_side = fabsf(command->side_move) < 0.045f ?
                        0.0f : command->side_move;
    float target_up = fabsf(command->up_move) < 0.045f ? 0.0f : command->up_move;
    float forward_rate = (self->grounded ? 5.0f : 3.2f) +
                         0.10f * bot->config.skill;
    float side_rate = (self->grounded ? 4.0f : 2.8f) +
                      0.10f * bot->config.skill;
    float up_rate = self->submerged ? 4.5f : 8.0f;

    if (!bot->movement_initialized) {
        bot->last_command.forward_move = 0.0f;
        bot->last_command.side_move = 0.0f;
        bot->last_command.up_move = 0.0f;
        bot->movement_initialized = 1;
    }
    /* Direction reversals pass through a neutral command instead of snapping
       from full forward/right to full backward/left in one server frame. */
    if (bot->last_command.forward_move * target_forward < -0.02f &&
        fabsf(bot->last_command.forward_move) > 0.07f)
        target_forward = 0.0f;
    if (bot->last_command.side_move * target_side < -0.02f &&
        fabsf(bot->last_command.side_move) > 0.07f)
        target_side = 0.0f;

    command->forward_move = pb_approach(bot->last_command.forward_move,
                                        target_forward,
                                        forward_rate * delta_seconds);
    command->side_move = pb_approach(bot->last_command.side_move,
                                     target_side,
                                     side_rate * delta_seconds);
    command->up_move = pb_approach(bot->last_command.up_move, target_up,
                                   up_rate * delta_seconds);
}

static void pb_hold_recovery(pb_bot_t *bot, const pb_world_t *world,
                             float forward, float side, float seconds,
                             pb_command_t *command)
{
    bot->recovery_forward = pb_clampf(forward, -1.0f, 1.0f);
    bot->recovery_side = pb_clampf(side, -1.0f, 1.0f);
    bot->recovery_until = world->time_seconds + seconds;
    command->forward_move = bot->recovery_forward;
    command->side_move = bot->recovery_side;
}

static void pb_apply_movement_safety(pb_bot_t *bot, const pb_world_t *world,
                                     const pb_self_t *self, float view_yaw,
                                     pb_command_t *command)
{
    pb_trace_result_t forward, down, crouched, jump_clearance;
    pb_vec3_t direction, start, end, below, jump_start, jump_end;
    float jump_rise;
    float yaw = view_yaw * PB_PI / 180.0f;
    if (!world->trace) return;
    if (world->time_seconds < bot->recovery_until) {
        command->forward_move = bot->recovery_forward;
        command->side_move = bot->recovery_side;
        command->actions &= ~PB_ACTION_JUMP;
        return;
    }
    direction.x = cosf(yaw) * command->forward_move + sinf(yaw) * command->side_move;
    direction.y = sinf(yaw) * command->forward_move - cosf(yaw) * command->side_move;
    direction.z = 0.0f;
    direction = pb_normalize(direction);
    if (pb_length_squared(direction) < 0.1f) return;
    start = self->position;
    end = pb_add(start, pb_scale(direction, 48.0f));
    forward = pb_trace(world, start, end, self->radius, self->standing_height,
                       PB_CONTENTS_SOLID);
    if (forward.fraction < 0.65f) {
        crouched = pb_trace(world, start, end, self->radius, self->crouching_height,
                            PB_CONTENTS_SOLID);
        if (!self->submerged && !crouched.starts_solid &&
            crouched.fraction > forward.fraction + 0.2f) {
            command->actions |= PB_ACTION_CROUCH;
        } else if (self->grounded &&
                   world->time_seconds >= bot->next_jump_time) {
            jump_rise = pb_clampf(self->standing_height * 0.9f, 32.0f, 56.0f);
            jump_start = start;
            jump_end = end;
            jump_start.z += jump_rise;
            jump_end.z += jump_rise;
            jump_clearance = pb_trace(world, jump_start, jump_end,
                                      self->radius, self->standing_height,
                                      PB_CONTENTS_SOLID);
            if (!jump_clearance.starts_solid &&
                jump_clearance.fraction >= 0.999f) {
                command->actions |= PB_ACTION_JUMP;
                bot->next_jump_time = world->time_seconds + 0.85 +
                    0.03 * (10 - bot->config.skill) +
                    0.20 * pb_random(bot);
            } else {
                command->forward_move *= -0.2f;
                command->side_move = bot->strafe_direction;
                pb_hold_recovery(bot, world, command->forward_move,
                                 command->side_move, 0.30f, command);
                return;
            }
        } else {
            command->forward_move *= -0.2f;
            command->side_move = bot->strafe_direction;
            pb_hold_recovery(bot, world, command->forward_move,
                             command->side_move, 0.30f, command);
            return;
        }
    }
    below = end;
    below.z -= 128.0f;
    down = pb_trace(world, end, below, self->radius, self->standing_height,
                    PB_CONTENTS_SOLID | PB_CONTENTS_HAZARD);
    if (self->grounded && (down.fraction >= 0.999f ||
                           (down.contents & PB_CONTENTS_HAZARD))) {
        pb_hold_recovery(bot, world, -command->forward_move,
                         -command->side_move, 0.38f, command);
        command->actions &= ~PB_ACTION_JUMP;
    }
}

static void pb_update_tactics(pb_bot_t *bot, const pb_world_t *world,
                              const pb_self_t *self, const pb_entity_t *enemy)
{
    float maximum = self->maximum_health > 0.0f ? self->maximum_health : 100.0f;
    if (bot->last_health < 0.0f) bot->last_health = self->health;
    if (self->was_damaged && self->health < bot->last_health) {
        bot->alert_yaw = pb_yaw_to(self->position, self->last_damage_origin);
        bot->alert_until = world->time_seconds + 0.45 + 0.055 * bot->config.skill;
        bot->next_enemy_scan = world->time_seconds;
    }
    if (enemy && (self->health < maximum * 0.28f ||
        (self->health < bot->last_health && self->health < maximum * 0.52f)))
        bot->retreat_until = world->time_seconds + 1.8 +
                             (1.0 - bot->aggression) * 2.2;
    if (self->health > maximum * 0.62f) bot->retreat_until = 0.0;
    bot->last_health = self->health;
}

static uint32_t pb_choose_powerup(pb_bot_t *bot, const pb_world_t *world,
                                  const pb_self_t *self, const pb_entity_t *enemy)
{
    uint32_t available = self->usable_powerups;
    if (world->time_seconds < bot->next_powerup_time) return 0;
    if (self->in_hazard && (available & PB_POWERUP_HAZARD)) return PB_POWERUP_HAZARD;
    if (self->submerged && self->air_remaining < 5.0f &&
        (available & PB_POWERUP_BREATHING)) return PB_POWERUP_BREATHING;
    if (enemy && (available & PB_POWERUP_DEFENSE)) return PB_POWERUP_DEFENSE;
    if (enemy && (available & PB_POWERUP_OFFENSE)) return PB_POWERUP_OFFENSE;
    return 0;
}

static int pb_choose_evasion_target(pb_bot_t *bot, const pb_world_t *world,
                                    const pb_self_t *self,
                                    const pb_entity_t *enemy,
                                    pb_vec3_t *target)
{
    pb_vec3_t threat = enemy ? enemy->position : bot->last_sighting;
    pb_vec3_t away = pb_normalize(pb_sub(self->position, threat));
    pb_vec3_t best = self->position;
    float radius = 150.0f + 9.0f * bot->config.skill;
    float best_score = -FLT_MAX;
    int found = 0;
    int i;
    if (world->time_seconds < bot->evasion_target_until &&
        pb_distance(self->position, bot->evasion_target) > 40.0f &&
        pb_directly_reachable(world, self, bot->evasion_target)) {
        *target = bot->evasion_target;
        return 1;
    }
    if (pb_length_squared(away) < 0.01f)
        away = pb_v3(cosf(bot->view_yaw * PB_PI / 180.0f),
                     sinf(bot->view_yaw * PB_PI / 180.0f), 0.0f);
    for (i = 0; i < 12; ++i) {
        float angle = (float)i * (2.0f * PB_PI / 12.0f);
        pb_vec3_t direction = pb_v3(cosf(angle), sinf(angle), 0.0f);
        pb_vec3_t candidate = pb_add(self->position, pb_scale(direction, radius));
        float alignment, score;
        if (!pb_directly_reachable(world, self, candidate)) continue;
        alignment = pb_dot(direction, away);
        score = alignment * 135.0f + pb_distance(candidate, threat) * 0.20f -
                pb_position_danger(bot, world, self, candidate) * 245.0f;
        if (score > best_score) {
            best = candidate;
            best_score = score;
            found = 1;
        }
    }
    if (found) {
        bot->evasion_target = best;
        bot->evasion_target_until = world->time_seconds + 0.48;
        *target = best;
    }
    return found;
}

static uint32_t pb_choose_roam_goal(pb_bot_t *bot, const pb_world_t *world,
                                    const pb_self_t *self)
{
    uint32_t best = PB_INVALID_INDEX;
    float best_score = FLT_MAX;
    size_t samples, i;
    if (!bot->node_count) return PB_INVALID_INDEX;
    samples = bot->node_count < 16 ? bot->node_count : 16;
    for (i = 0; i < samples; ++i) {
        uint32_t node = bot->node_count <= samples ? (uint32_t)i :
                        pb_random_u32(bot) % (uint32_t)bot->node_count;
        float distance = pb_distance(self->position, bot->nodes[node].position);
        float score = pb_position_danger(bot, world, self, bot->nodes[node].position) *
                      850.0f - pb_clampf(distance, 0.0f, 700.0f) * 0.08f;
        if (score < best_score) {
            best = node;
            best_score = score;
        }
    }
    return best;
}

static int pb_choose_navigation_target(pb_bot_t *bot, const pb_world_t *world,
                                       const pb_self_t *self, const pb_entity_t *enemy,
                                       int enemy_visible,
                                       const pb_tactical_choice_t *choice,
                                       pb_vec3_t *move_target, uint32_t *objective_id)
{
    pb_vec3_t destination;
    uint32_t previous_pickup = bot->pickup_id;
    int have_destination = 0;
    bot->pickup_id = PB_INVALID_ID;

    if (choice->tactic == PB_TACTIC_ENGAGE && enemy && enemy_visible) {
        *move_target = enemy->position;
        *objective_id = enemy->id;
        bot->route_count = 0;
        return 1;
    }
    if (choice->tactic == PB_TACTIC_EVADE && enemy &&
        pb_choose_evasion_target(bot, world, self, enemy, move_target)) {
        bot->route_count = 0;
        bot->route_position = 0;
        return 1;
    }
    if ((choice->tactic == PB_TACTIC_RECOVER ||
         choice->tactic == PB_TACTIC_SCAVENGE) && choice->pickup) {
        destination = choice->pickup->position;
        *objective_id = choice->pickup->id;
        if (previous_pickup != choice->pickup->id) {
            bot->route_count = 0;
            bot->route_position = 0;
            bot->next_route_time = 0.0;
            bot->objective_commit_until = world->time_seconds + 0.80;
        }
        bot->pickup_id = choice->pickup->id;
        have_destination = 1;
    } else if (choice->tactic == PB_TACTIC_PURSUE && enemy &&
               world->time_seconds < bot->target_memory_until) {
        destination = bot->last_sighting;
        *objective_id = enemy->id;
        have_destination = 1;
    }

    if (have_destination && pb_directly_reachable(world, self, destination)) {
        *move_target = destination;
        bot->route_count = 0;
        return 1;
    }
    if (have_destination && world->time_seconds >= bot->next_route_time) {
        if (!pb_find_route(bot, world, self, destination) && *objective_id != PB_INVALID_ID)
            pb_remember_unreachable(bot, *objective_id, world->time_seconds, 8.0f);
        bot->next_route_time = world->time_seconds + 0.7;
    }
    if (pb_route_target(bot, self, move_target)) return 1;

    if (bot->node_count > 1 && world->time_seconds >= bot->next_roam_time) {
        uint32_t goal = pb_choose_roam_goal(bot, world, self);
        if (goal != PB_INVALID_INDEX)
            pb_find_route(bot, world, self, bot->nodes[goal].position);
        bot->next_roam_time = world->time_seconds + 2.0;
    }
    if (pb_route_target(bot, self, move_target)) return 1;
    destination.x = self->position.x + cosf(bot->view_yaw * PB_PI / 180.0f) * 96.0f;
    destination.y = self->position.y + sinf(bot->view_yaw * PB_PI / 180.0f) * 96.0f;
    destination.z = self->position.z;
    *move_target = destination;
    return 1;
}

static void pb_check_stuck(pb_bot_t *bot, const pb_world_t *world,
                           const pb_self_t *self, uint32_t objective_id,
                           const pb_command_t *command)
{
    int moving = fabsf(command->forward_move) > 0.1f || fabsf(command->side_move) > 0.1f;
    float threshold = pb_clampf(bot->config.movement_speed * 0.025f, 4.0f, 20.0f);
    if (world->time_seconds < bot->next_stuck_time) return;
    if (moving && pb_distance(self->position, bot->stuck_position) < threshold) ++bot->stuck_count;
    else bot->stuck_count = 0;
    bot->stuck_position = self->position;
    bot->next_stuck_time = world->time_seconds + 0.6;
    if (bot->stuck_count < 2) return;
    pb_learn_route_failure(bot, self);
    pb_remember_unreachable(bot, objective_id, world->time_seconds, 6.0f);
    bot->route_count = 0;
    bot->route_position = 0;
    bot->pickup_id = PB_INVALID_ID;
    bot->strafe_direction = -bot->strafe_direction;
    bot->stuck_count = 0;
}

int pb_bot_update(pb_bot_t *bot, const pb_world_t *world,
                  const pb_self_t *self, pb_command_t *command)
{
    const pb_entity_t *enemy;
    const pb_weapon_t *weapon;
    pb_tactical_choice_t choice;
    pb_vec3_t move_target;
    uint32_t objective_id = PB_INVALID_ID, powerup;
    float distance = -1.0f, desired_yaw, desired_pitch, turn_rate;
    float delta_seconds;
    int enemy_visible, has_move_target;
    if (!bot || !world || !self || !command ||
        (!world->entities && world->entity_count) ||
        (!self->weapons && self->weapon_count)) return 0;

    memset(command, 0, sizeof(*command));
    command->selected_weapon_id = PB_INVALID_ID;
    command->focus_entity_id = PB_INVALID_ID;
    bot->last_update_time = world->time_seconds;
    delta_seconds = world->delta_seconds > 0.0f ?
                    pb_clampf(world->delta_seconds, 0.001f, 0.25f) : 1.0f / 60.0f;
    if (bot->last_health < 0.0f) {
        bot->view_yaw = self->view_yaw;
        bot->view_pitch = self->view_pitch;
        bot->stuck_position = self->position;
        bot->last_health = self->health;
    }

    enemy = pb_find_enemy(bot, world, self);
    enemy_visible = enemy && pb_visible(world, self, enemy);
    if (enemy) distance = pb_distance(self->position, enemy->position);
    pb_update_tactics(bot, world, self, enemy);
    bot->local_danger = pb_position_danger(bot, world, self, self->position);
    weapon = pb_choose_weapon(bot, world, self, distance);
    if (weapon && weapon->id != self->active_weapon_id)
        command->selected_weapon_id = weapon->id;
    if (!weapon) weapon = pb_find_weapon(self, self->active_weapon_id);
    choice = pb_choose_tactic(bot, world, self, enemy, enemy_visible,
                              weapon, distance);

    desired_yaw = bot->view_yaw;
    desired_pitch = 0.0f;
    if (enemy_visible) {
        pb_aim(bot, world, self, enemy, weapon, &desired_yaw, &desired_pitch);
        command->focus_entity_id = enemy->id;
        if (pb_should_fire(bot, world, self, enemy, weapon, distance,
                           desired_yaw, desired_pitch)) command->actions |= PB_ACTION_ATTACK;
    }

    has_move_target = pb_choose_navigation_target(bot, world, self, enemy,
                                                   enemy_visible, &choice,
                                                   &move_target, &objective_id);
    if (enemy_visible && choice.tactic == PB_TACTIC_ENGAGE)
        pb_combat_move(bot, world, weapon, distance, command);
    else if (has_move_target) pb_move_toward(bot, self, move_target, command);
    if (!enemy_visible && world->time_seconds < bot->alert_until)
        desired_yaw = bot->alert_yaw;
    else if (!enemy_visible && has_move_target)
        desired_yaw = pb_yaw_to(self->position, move_target);

    if (self->submerged) {
        float dz = has_move_target ? move_target.z - self->position.z : 0.0f;
        command->up_move = self->air_remaining < 3.0f ? 1.0f :
                           dz > 20.0f ? 0.9f : dz < -28.0f ? -0.65f : 0.2f;
    }
    if (bot->config.skill > 3)
        pb_avoid_projectiles(bot, world, self, bot->view_yaw, command);
    pb_smooth_movement(bot, self, delta_seconds, command);
    pb_apply_movement_safety(bot, world, self, bot->view_yaw, command);

    powerup = pb_choose_powerup(bot, world, self, enemy);
    if (powerup) {
        command->actions |= PB_ACTION_USE_POWERUP;
        command->use_powerup = powerup;
        bot->next_powerup_time = world->time_seconds + 0.75;
    }

    turn_rate = 18.0f + 8.0f * bot->config.skill;
    bot->view_yaw = pb_approach_angle(bot->view_yaw, desired_yaw,
                                      turn_rate * delta_seconds);
    desired_pitch = pb_clampf(desired_pitch, -89.0f, 89.0f);
    bot->view_pitch += (desired_pitch - bot->view_pitch) *
                       pb_clampf(delta_seconds * (3.0f + 0.65f * bot->config.skill),
                                 0.0f, 1.0f);
    command->look_yaw = bot->view_yaw;
    command->look_pitch = bot->view_pitch;
    command->forward_move = pb_clampf(command->forward_move, -1.0f, 1.0f);
    command->side_move = pb_clampf(command->side_move, -1.0f, 1.0f);
    command->up_move = pb_clampf(command->up_move, -1.0f, 1.0f);
    pb_check_stuck(bot, world, self, objective_id, command);
    bot->last_command = *command;
    return 1;
}

void pb_bot_get_debug_state(const pb_bot_t *bot, pb_debug_state_t *state)
{
    size_t i;
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->target_id = PB_INVALID_ID;
    state->pickup_id = PB_INVALID_ID;
    state->route_goal = PB_INVALID_INDEX;
    if (!bot) return;
    state->target_id = bot->target_id;
    state->pickup_id = bot->pickup_id;
    state->route_goal = bot->route_goal;
    state->route_length = bot->route_count;
    state->route_position = bot->route_position;
    state->retreating = bot->tactic == PB_TACTIC_EVADE ||
                        bot->tactic == PB_TACTIC_RECOVER ||
                        bot->retreat_until > bot->last_update_time;
    state->tactic = bot->tactic;
    state->local_danger = bot->local_danger;
    for (i = 0; i < PB_UNREACHABLE_COUNT; ++i)
        if (bot->unreachable_id[i] != PB_INVALID_ID &&
            bot->unreachable_until[i] > bot->last_update_time)
            ++state->remembered_unreachable;
}
