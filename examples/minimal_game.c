#include "purge_bot.h"

#include <stdio.h>
#include <string.h>

/*
 * Replace this with the host game's collision query. The sample world is
 * empty, so every trace reaches its endpoint.
 */
static pb_trace_result_t game_trace(void *user, pb_vec3_t start, pb_vec3_t end,
                                    float radius, float height,
                                    uint32_t contents_mask)
{
    pb_trace_result_t result;
    (void)user;
    (void)start;
    (void)radius;
    (void)height;
    (void)contents_mask;
    memset(&result, 0, sizeof(result));
    result.fraction = 1.0f;
    result.end_position = end;
    result.hit_entity_id = PB_INVALID_ID;
    return result;
}

int main(void)
{
    pb_config_t config = pb_default_config();
    pb_weapon_t weapon;
    pb_entity_t enemy;
    pb_self_t self_state;
    pb_world_t world;
    pb_command_t command;
    pb_bot_t *bot;
    int frame;

    memset(&weapon, 0, sizeof(weapon));
    weapon.id = 7;
    weapon.style = PB_WEAPON_HITSCAN;
    weapon.flags = PB_WEAPON_AUTOMATIC;
    weapon.ammo = 100;
    weapon.ammo_per_shot = 1;
    weapon.ideal_range = 550.0f;
    weapon.maximum_range = 1200.0f;
    weapon.refire_seconds = 0.1f;
    weapon.utility = 80.0f;

    memset(&enemy, 0, sizeof(enemy));
    enemy.id = 42;
    enemy.kind = PB_ENTITY_ACTOR;
    enemy.relationship = PB_RELATION_HOSTILE;
    enemy.flags = PB_ENTITY_ALIVE | PB_ENTITY_GROUNDED;
    enemy.position.x = 500.0f;
    enemy.velocity.y = 90.0f;
    enemy.radius = 16.0f;
    enemy.height = 56.0f;
    enemy.health = 100.0f;
    enemy.maximum_health = 100.0f;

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
    self_state.weapons = &weapon;
    self_state.weapon_count = 1;
    self_state.active_weapon_id = weapon.id;

    memset(&world, 0, sizeof(world));
    world.delta_seconds = 1.0f / 60.0f;
    world.entities = &enemy;
    world.entity_count = 1;
    world.trace = game_trace;

    config.skill = 7;
    config.seed = 12345;
    bot = pb_bot_create(&config);
    if (!bot) {
        fputs("Could not create Purge Bot.\n", stderr);
        return 1;
    }

    for (frame = 0; frame < 120; ++frame) {
        world.time_seconds = frame * world.delta_seconds;
        if (!pb_bot_update(bot, &world, &self_state, &command)) {
            fputs("Bot update rejected the snapshot.\n", stderr);
            pb_bot_destroy(bot);
            return 1;
        }

        /* A real adapter maps these normalized values to its own user command. */
        self_state.view_yaw = command.look_yaw;
        self_state.view_pitch = command.look_pitch;
        if ((frame % 30) == 0) {
            printf("frame=%3d target=%u yaw=%7.2f move=(%5.2f,%5.2f) attack=%s\n",
                   frame, command.focus_entity_id, command.look_yaw,
                   command.forward_move, command.side_move,
                   (command.actions & PB_ACTION_ATTACK) ? "yes" : "no");
        }
    }

    pb_bot_destroy(bot);
    return 0;
}
