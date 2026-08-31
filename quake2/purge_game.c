#include "../include/purge_bot.h"
#include "g_local.h"
#include "purge_game.h"
#include "purge_q2.h"

#if defined(WIN32) || defined(_WIN32)
#include <direct.h>
#define PURGE_PATH_SEPARATOR '\\'
#define PURGE_PATH_SEPARATOR_STRING "\\"
#else
#include <sys/stat.h>
#define PURGE_PATH_SEPARATOR '/'
#define PURGE_PATH_SEPARATOR_STRING "/"
#endif

#define PURGE_MAX_MAPS 256
#define PURGE_MAX_NODES 2048
#define PURGE_NEAR_NODE_DISTANCE 90.0f
#define PURGE_LINK_DISTANCE 280.0f
#define PURGE_ROUTE_SIGNATURE "CRBOT.ROUTE.MAP.01."

typedef char purge_map_name_t[32];

static path_node_t *purge_nodes;
static edict_t *purge_navigation_manager;
static int purge_node_count;
static unsigned int purge_navigation_revision;
static qboolean purge_navigation_ready;

static bot_info_pers_t *purge_profiles;
static int purge_profile_count;
static int purge_bot_number = 1;

static purge_map_name_t purge_map_list[PURGE_MAX_MAPS];
static int purge_map_count;
static int purge_next_map_index;
char purge_next_map_name[64];

void CopyToBodyQue(edict_t *ent);
static void PurgeGame_LoadMapList(void);

static float PurgeGame_DistanceSquared(const vec3_t a, const vec3_t b)
{
    float x = a[0] - b[0];
    float y = a[1] - b[1];
    float z = a[2] - b[2];
    return x * x + y * y + z * z;
}

static float PurgeGame_Distance(const vec3_t a, const vec3_t b)
{
    return sqrtf(PurgeGame_DistanceSquared(a, b));
}

static qboolean PurgeGame_PositionReachable(const vec3_t start, const vec3_t end)
{
    trace_t trace = gi.trace((vec3_t) {start[0], start[1], start[2]},
                             vec3_origin, vec3_origin,
                             (vec3_t) {end[0], end[1], end[2]}, NULL,
                             CONTENTS_SOLID | CONTENTS_WINDOW |
                             CONTENTS_SLIME | CONTENTS_LAVA |
                             CONTENTS_PLAYERCLIP);
    return trace.fraction == 1.0f;
}

static void PurgeGame_AddDirectedLink(path_node_t *from, path_node_t *to,
                                      float cost)
{
    int i;

    if (!from || !to || from == to) return;
    for (i = 0; i < MAX_NODE_LINKS; ++i) {
        if (from->link_to[i] == to) return;
        if (!from->link_to[i]) {
            from->link_to[i] = to;
            from->link_dist[i] = cost;
            ++purge_navigation_revision;
            return;
        }
    }
}

static void PurgeGame_AddTwoWayLink(path_node_t *one, path_node_t *two)
{
    float cost;

    if (!one || !two || one == two) return;
    cost = PurgeGame_Distance(one->position, two->position);
    PurgeGame_AddDirectedLink(one, two, cost);
    PurgeGame_AddDirectedLink(two, one, cost);
}

static void PurgeGame_LinkNearby(path_node_t *new_node)
{
    path_node_t *node;
    const float max_distance_squared = PURGE_LINK_DISTANCE * PURGE_LINK_DISTANCE;

    for (node = purge_nodes; node; node = node->next) {
        if (node == new_node) continue;
        if (PurgeGame_DistanceSquared(new_node->position, node->position) >
            max_distance_squared) continue;
        if (!PurgeGame_PositionReachable(new_node->position, node->position))
            continue;
        PurgeGame_AddTwoWayLink(new_node, node);
    }
}

static path_node_t *PurgeGame_InsertNode(const vec3_t position, int flags,
                                         edict_t *item)
{
    path_node_t *node;

    if (purge_node_count >= PURGE_MAX_NODES) return NULL;
    node = gi.TagMalloc(sizeof(*node), TAG_GAME);
    if (!node) return NULL;
    memset(node, 0, sizeof(*node));
    VectorCopy(position, node->position);
    node->flags = flags;
    node->item = item;
    node->purge_index = PB_INVALID_INDEX;
    node->next = purge_nodes;
    purge_nodes = node;
    ++purge_node_count;
    ++purge_navigation_revision;
    PurgeGame_LinkNearby(node);
    return node;
}

static path_node_t *PurgeGame_FindNearbyNode(const vec3_t position)
{
    path_node_t *node;
    const float minimum_squared = PURGE_NEAR_NODE_DISTANCE *
                                  PURGE_NEAR_NODE_DISTANCE;

    for (node = purge_nodes; node; node = node->next) {
        if (PurgeGame_DistanceSquared(position, node->position) <=
                minimum_squared &&
            PurgeGame_PositionReachable(position, node->position))
            return node;
    }
    return NULL;
}

static void PurgeGame_RecordPlayerPosition(edict_t *player, int flags)
{
    path_node_t *nearby;

    if (!player || purge_node_count >= PURGE_MAX_NODES) return;
    if (player->prev_node &&
        PurgeGame_DistanceSquared(player->s.origin,
                                  player->prev_node->position) <
            PURGE_NEAR_NODE_DISTANCE * PURGE_NEAR_NODE_DISTANCE &&
        PurgeGame_PositionReachable(player->s.origin,
                                    player->prev_node->position))
        return;

    nearby = PurgeGame_FindNearbyNode(player->s.origin);
    if (nearby) {
        player->prev_node = nearby;
        return;
    }

    nearby = PurgeGame_InsertNode(player->s.origin, flags, NULL);
    if (nearby && player->prev_node)
        PurgeGame_AddTwoWayLink(nearby, player->prev_node);
    player->prev_node = nearby;
}

static void PurgeGame_BuildPath(char *output, size_t output_size,
                                const char *relative_name)
{
    size_t length;

    if (!output || output_size == 0) return;
    output[0] = '\0';
    if (base_path && base_path->string && base_path->string[0])
        Com_sprintf(output, output_size, "%s", base_path->string);
    length = strlen(output);
    while (length && output[length - 1] == ' ')
        output[--length] = '\0';
    if (length && output[length - 1] != PURGE_PATH_SEPARATOR)
        Com_sprintf(output + length, output_size - length, "%s",
                    PURGE_PATH_SEPARATOR_STRING);
    length = strlen(output);
    if (game_path && game_path->string && game_path->string[0]) {
        Com_sprintf(output + length, output_size - length, "%s%s",
                    game_path->string, PURGE_PATH_SEPARATOR_STRING);
        length = strlen(output);
    }
    Com_sprintf(output + length, output_size - length, "%s", relative_name);
}

static void PurgeGame_LoadNavigationFile(void)
{
    FILE *file;
    char filename[256];
    char relative_name[96];
    char signature[sizeof(PURGE_ROUTE_SIGNATURE)];
    char reserved_header[256];
    int reserved[20];
    vec3_t position;
    int flags;
    int loaded = 0;

    Com_sprintf(relative_name, sizeof(relative_name), "nodemaps%s%s.crn",
                PURGE_PATH_SEPARATOR_STRING, level.mapname);
    PurgeGame_BuildPath(filename, sizeof(filename), relative_name);
    file = fopen(filename, "rb");
    if (!file) return;

    if (fread(signature, sizeof(signature), 1, file) != 1 ||
        memcmp(signature, PURGE_ROUTE_SIGNATURE, sizeof(signature)) != 0 ||
        fread(reserved_header, sizeof(reserved_header), 1, file) != 1) {
        gi.dprintf("Purge Bot: invalid node map %s\n", relative_name);
        fclose(file);
        return;
    }

    while (fread(reserved, sizeof(reserved), 1, file) == 1) {
        if (reserved[0]) break;
        if (fread(position, sizeof(position), 1, file) != 1 ||
            fread(&flags, sizeof(flags), 1, file) != 1) {
            gi.dprintf("Purge Bot: truncated node map %s\n", relative_name);
            break;
        }
        if (PurgeGame_InsertNode(position, flags, NULL)) ++loaded;
    }
    fclose(file);
    gi.dprintf("Purge Bot: loaded %d route nodes from %s\n", loaded,
               relative_name);
}

static void PurgeGame_BuildNavigation(void)
{
    edict_t *entity;

    if (purge_navigation_ready) return;
    for (entity = g_edicts + 1;
         entity < &g_edicts[globals.num_edicts]; ++entity) {
        if (!entity->inuse || !entity->item || !entity->item->pickup) continue;
        PurgeGame_InsertNode(entity->s.origin, 0, entity);
    }
    PurgeGame_LoadNavigationFile();
    purge_navigation_ready = true;
    ++purge_navigation_revision;
    gi.dprintf("Purge Bot: navigation ready (%d nodes)\n", purge_node_count);
}

void PurgeGame_LoadBrainNavigation(struct pb_bot *brain)
{
    path_node_t *node;
    int i;

    if (!brain) return;
    pb_bot_nav_clear(brain);
    for (node = purge_nodes; node; node = node->next) {
        uint32_t flags = 0;
        if (node->flags & NF_ELEVATOR) flags |= PB_NAV_ELEVATOR;
        if (node->flags & NF_TELEPORT) flags |= PB_NAV_TELEPORT;
        if (node->flags & NF_DOOR) flags |= PB_NAV_DOOR;
        if (node->flags & NF_BUTTON) flags |= PB_NAV_BUTTON;
        if (node->flags & NF_LADDER) flags |= PB_NAV_LADDER;
        node->purge_index = pb_bot_nav_add_node(
            brain,
            (pb_vec3_t) {node->position[0], node->position[1],
                         node->position[2]},
            flags);
    }
    for (node = purge_nodes; node; node = node->next) {
        if (node->purge_index == PB_INVALID_INDEX) continue;
        for (i = 0; i < MAX_NODE_LINKS; ++i) {
            path_node_t *linked = node->link_to[i];
            if (!linked || linked->purge_index == PB_INVALID_INDEX) continue;
            pb_bot_nav_link(brain, node->purge_index, linked->purge_index,
                            node->link_dist[i], 0);
        }
    }
}

unsigned int PurgeGame_NavigationRevision(void)
{
    return purge_navigation_revision;
}

static int PurgeGame_FindFreeClientSlot(void)
{
    int i;

    for (i = 0; i < game.maxclients; ++i) {
        edict_t *entity = g_edicts + i + 1;
        if (!entity->inuse && !entity->client->inuse) return i;
    }
    return -1;
}

static void PurgeGame_CopyString(char *destination, size_t capacity,
                                 const char *source)
{
    if (!capacity) return;
    if (!source) source = "";
    strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

static void PurgeGame_ApplyProfile(edict_t *bot)
{
    Com_sprintf(bot->client->pers.userinfo,
                sizeof(bot->client->pers.userinfo),
                "\\msg\\1\\rate\\25000\\name\\%s\\skin\\%s\\fov\\90\\hand\\0\\ip\\loopback",
                bot->bot_pers->name, bot->bot_pers->skin);
    PurgeGame_CopyString(bot->client->pers.netname,
                         sizeof(bot->client->pers.netname),
                         bot->bot_pers->name);
    bot->client->pers.team_no = bot->bot_pers->team_no;
    gi.configstring(CS_PLAYERSKINS + bot->bot_pers->playernum,
                    va("%s\\%s", bot->bot_pers->name,
                       bot->bot_pers->skin));
}

static void PurgeGame_RegisterProfile(const bot_info_pers_t *profile)
{
    int i;

    for (i = 0; i < purge_profile_count; ++i) {
        if (purge_profiles[i].b_inuse) continue;
        purge_profiles[i] = *profile;
        purge_profiles[i].b_inuse = true;
        return;
    }
}

static void PurgeGame_FreeBotEntity(edict_t *bot)
{
    if (!bot) return;
    PurgeQ2_Destroy(bot);
    if (bot->bot_pers) gi.TagFree(bot->bot_pers);
    if (bot->bot_info) gi.TagFree(bot->bot_info);
    bot->bot_pers = NULL;
    bot->bot_info = NULL;
    if (bot->client) bot->client->inuse = false;
    gi.unlinkentity(bot);
    bot->s.modelindex = 0;
    bot->s.modelindex2 = 0;
    bot->solid = SOLID_NOT;
    bot->inuse = false;
    bot->classname = "disconnected";
}

static qboolean PurgeGame_JoinCtfTeam(edict_t *bot)
{
    int team;
    int red = 0;
    int blue = 0;
    int i;

    if (!ctf->value || bot->client->resp.ctf_team == CTF_TEAM1 ||
        bot->client->resp.ctf_team == CTF_TEAM2)
        return false;
    if (bot->bot_pers->team_no > 0)
        team = (bot->bot_pers->team_no & 1) ? CTF_TEAM1 : CTF_TEAM2;
    else {
        for (i = 1; i <= (int)maxclients->value; ++i) {
            edict_t *player = &g_edicts[i];
            if (!player->inuse || player == bot) continue;
            if (player->client->resp.ctf_team == CTF_TEAM1) ++red;
            if (player->client->resp.ctf_team == CTF_TEAM2) ++blue;
        }
        team = red <= blue ? CTF_TEAM1 : CTF_TEAM2;
    }
    CTFJoinTeam(bot, team);
    return true;
}

static void PurgeGame_RespawnThink(edict_t *bot);

static void PurgeGame_Die(edict_t *bot, edict_t *inflictor,
                          edict_t *attacker, int damage, vec3_t point)
{
    PurgeQ2_Destroy(bot);
    player_die(bot, inflictor, attacker, damage, point);
    bot->think = PurgeGame_RespawnThink;
    bot->nextthink = level.time + 2.0f;
}

static void PurgeGame_RespawnThink(edict_t *bot)
{
    qboolean first_spawn;
    qboolean spawned_by_ctf;

    if (!purge_navigation_ready) {
        bot->nextthink = level.time + FRAMETIME;
        return;
    }

    first_spawn = bot->classname && !strcmp(bot->classname, "new_purge_bot");
    if (!first_spawn && bot->deadflag == DEAD_DEAD &&
        bot->takedamage != DAMAGE_NO)
        CopyToBodyQue(bot);

    spawned_by_ctf = PurgeGame_JoinCtfTeam(bot);
    if (!spawned_by_ctf) PutClientInServer(bot);
    bot->classname = "purge_bot";
    bot->client->pers.team_no = bot->bot_pers->team_no;
    bot->pain = player_pain;
    bot->die = PurgeGame_Die;
    bot->think = PurgeQ2_Think;
    bot->nextthink = level.time + FRAMETIME;

    if (first_spawn) {
        gi.dprintf("Purge Bot: %s entered the game\n",
                   bot->client->pers.netname);
        if (bot_announcements->value)
            gi.bprintf(PRINT_MEDIUM, "%s entered the game as a Purge Bot\n",
                       bot->client->pers.netname);
    }
    bot->s.event = EV_PLAYER_TELEPORT;
}

static edict_t *PurgeGame_CreateBotEntity(const bot_info_pers_t *profile,
                                          float spawn_delay)
{
    edict_t *bot;
    int slot = profile->playernum;

    if (slot < 0 || slot >= game.maxclients) return NULL;
    bot = g_edicts + slot + 1;
    G_InitEdict(bot);
    bot->bot_pers = gi.TagMalloc(sizeof(*bot->bot_pers), TAG_GAME);
    bot->bot_info = gi.TagMalloc(sizeof(*bot->bot_info), TAG_GAME);
    if (!bot->bot_pers || !bot->bot_info) {
        PurgeGame_FreeBotEntity(bot);
        return NULL;
    }
    memset(bot->bot_info, 0, sizeof(*bot->bot_info));
    *bot->bot_pers = *profile;
    bot->client->inuse = true;
    InitClientResp(bot->client);
    InitClientPersistant(bot->client);
    PurgeGame_ApplyProfile(bot);
    bot->classname = "new_purge_bot";
    bot->think = PurgeGame_RespawnThink;
    bot->nextthink = level.time + spawn_delay;
    return bot;
}

void PurgeGame_AddBot(const char *name, int skill, const char *skin,
                      int team, const char *model)
{
    bot_info_pers_t profile;
    int slot;
    char full_skin[64];

    if (!deathmatch->value) {
        gi.dprintf("Purge Bot requires deathmatch 1.\n");
        return;
    }
    slot = PurgeGame_FindFreeClientSlot();
    if (slot < 0) {
        gi.dprintf("Purge Bot: no free client slot; increase maxclients.\n");
        return;
    }

    memset(&profile, 0, sizeof(profile));
    profile.skill = skill < 1 ? 5 : (skill > 10 ? 10 : skill);
    profile.team_no = team;
    profile.speed = 120.0f + 18.0f * profile.skill;
    profile.playernum = slot;
    profile.b_inuse = true;

    if (!model || !model[0]) model = bot_model->string;
    if (!skin || !skin[0]) skin = bot_skin->string;
    if (strchr(skin, '/'))
        PurgeGame_CopyString(full_skin, sizeof(full_skin), skin);
    else
        Com_sprintf(full_skin, sizeof(full_skin), "%s/%s", model, skin);
    PurgeGame_CopyString(profile.skin, sizeof(profile.skin), full_skin);
    Com_sprintf(profile.model, sizeof(profile.model), "players/%s/tris.md2",
                model);
    if (name && name[0])
        PurgeGame_CopyString(profile.name, sizeof(profile.name), name);
    else
        Com_sprintf(profile.name, sizeof(profile.name), "Purge%d",
                    purge_bot_number++);

    if (PurgeGame_CreateBotEntity(&profile, 0.1f + random()))
        PurgeGame_RegisterProfile(&profile);
}

void PurgeGame_RemoveBot(const char *name)
{
    edict_t *bot;
    int i;

    if (!name || !name[0]) return;
    for (bot = g_edicts + 1; bot <= g_edicts + game.maxclients; ++bot) {
        if (!bot->inuse || !bot->bot_info || !bot->client) continue;
        if (Q_stricmp(bot->client->pers.netname, (char *)name)) continue;
        for (i = 0; i < purge_profile_count; ++i) {
            if (purge_profiles[i].b_inuse &&
                purge_profiles[i].playernum == bot->bot_pers->playernum) {
                memset(&purge_profiles[i], 0, sizeof(purge_profiles[i]));
                break;
            }
        }
        gi.dprintf("Purge Bot: %s disconnected\n",
                   bot->client->pers.netname);
        if (bot_announcements->value)
            gi.bprintf(PRINT_HIGH, "%s disconnected\n",
                       bot->client->pers.netname);
        PurgeGame_FreeBotEntity(bot);
        return;
    }
    gi.dprintf("Purge Bot: bot '%s' was not found.\n", name);
}

static void PurgeGame_RespawnPendingBots(void)
{
    int i;

    for (i = 0; i < purge_profile_count; ++i) {
        int slot;
        if (!purge_profiles[i].b_inuse || purge_profiles[i].playernum >= 0)
            continue;
        slot = PurgeGame_FindFreeClientSlot();
        if (slot < 0) return;
        purge_profiles[i].playernum = slot;
        PurgeGame_CreateBotEntity(&purge_profiles[i], 0.1f + random());
    }
}

static void PurgeGame_NavigationThink(edict_t *manager)
{
    edict_t *player;

    manager->nextthink = level.time + 0.3f;
    PurgeGame_BuildNavigation();
    PurgeGame_RespawnPendingBots();

    for (player = g_edicts + 1; player <= g_edicts + game.maxclients;
         ++player) {
        int flags = 0;
        if (!player->inuse || !player->client || player->bot_info ||
            player->deadflag == DEAD_DEAD) continue;
        if (player->watertype & (CONTENTS_LAVA | CONTENTS_SLIME)) continue;
        if (!player->groundentity && player->waterlevel == 0) continue;
        PurgeGame_RecordPlayerPosition(player, flags);
    }
}

void PurgeGame_Init(void)
{
    path_node_t *node;

    while (purge_nodes) {
        node = purge_nodes;
        purge_nodes = node->next;
        gi.TagFree(node);
    }
    purge_node_count = 0;
    purge_navigation_ready = false;
    ++purge_navigation_revision;
    purge_bot_number = 1;
    PurgeGame_LoadMapList();

    /* SpawnEntities clears level edicts before this runs, so any manager
       pointer from the previous map is stale and must not be freed here. */
    purge_navigation_manager = NULL;
    purge_navigation_manager = G_Spawn();
    purge_navigation_manager->classname = "purge_navigation_manager";
    purge_navigation_manager->svflags |= SVF_NOCLIENT;
    purge_navigation_manager->solid = SOLID_NOT;
    purge_navigation_manager->think = PurgeGame_NavigationThink;
    purge_navigation_manager->nextthink = level.time + 1.0f;
    gi.linkentity(purge_navigation_manager);

    gi.dprintf("%s initialized\n", PURGE_Q2_VERSION);
}

void PurgeGame_InitGlobals(void)
{
    size_t bytes;

    purge_profile_count = game.maxclients;
    if (purge_profiles) gi.TagFree(purge_profiles);
    bytes = (size_t)purge_profile_count * sizeof(*purge_profiles);
    purge_profiles = gi.TagMalloc((int)bytes, TAG_GAME);
    memset(purge_profiles, 0, bytes);
}

void PurgeGame_ClientConnect(edict_t *ent)
{
    int slot;
    int i;
    qboolean was_in_use;
    edict_t *bot;

    if (!ent) return;
    slot = (int)(ent - g_edicts - 1);
    was_in_use = ent->inuse;
    ent->inuse = true;
    for (bot = g_edicts + 1; bot <= g_edicts + game.maxclients; ++bot) {
        if (!bot->inuse || !bot->bot_info || !bot->bot_pers) continue;
        if (bot->bot_pers->playernum != slot) continue;
        for (i = 0; i < purge_profile_count; ++i) {
            if (purge_profiles[i].b_inuse &&
                purge_profiles[i].playernum == slot)
                memset(&purge_profiles[i], 0, sizeof(purge_profiles[i]));
        }
        PurgeGame_FreeBotEntity(bot);
        break;
    }
    ent->inuse = was_in_use;
}

void PurgeGame_ExitLevel(void)
{
    edict_t *bot;
    int i;

    for (bot = g_edicts + 1; bot <= g_edicts + game.maxclients; ++bot) {
        if (!bot->inuse || !bot->bot_info || !bot->bot_pers) continue;
        for (i = 0; i < purge_profile_count; ++i) {
            if (!purge_profiles[i].b_inuse ||
                purge_profiles[i].playernum != bot->bot_pers->playernum)
                continue;
            purge_profiles[i] = *bot->bot_pers;
            purge_profiles[i].playernum = -1;
            purge_profiles[i].b_inuse = true;
            break;
        }
        PurgeGame_FreeBotEntity(bot);
    }
}

static void PurgeGame_LoadMapList(void)
{
    FILE *file;
    char filename[256];
    char line[256];

    purge_map_count = 0;
    PurgeGame_BuildPath(filename, sizeof(filename), "maplist.txt");
    file = fopen(filename, "rt");
    if (!file) return;
    while (purge_map_count < PURGE_MAX_MAPS && fgets(line, sizeof(line), file)) {
        size_t length;
        if (!line[0] || strchr("#;/\\ \r\n", line[0])) continue;
        length = strlen(line);
        while (length && (line[length - 1] == '\r' || line[length - 1] == '\n'))
            line[--length] = '\0';
        if (!length) continue;
        PurgeGame_CopyString(purge_map_list[purge_map_count],
                             sizeof(purge_map_list[purge_map_count]), line);
        ++purge_map_count;
    }
    fclose(file);
    if (purge_map_count) purge_next_map_index %= purge_map_count;
}

qboolean PurgeGame_MapCycle(void)
{
    int candidate;

    if (!map_cycle || !(int)map_cycle->value || purge_map_count < 2)
        return false;
    if ((int)map_cycle->value == 2) {
        do {
            candidate = rand() % purge_map_count;
        } while (candidate == purge_next_map_index);
        purge_next_map_index = candidate;
    } else {
        purge_next_map_index = (purge_next_map_index + 1) % purge_map_count;
    }
    PurgeGame_CopyString(purge_next_map_name, sizeof(purge_next_map_name),
                         purge_map_list[purge_next_map_index]);
    return true;
}

void PurgeGame_SaveNavigation(edict_t *requester)
{
    FILE *file;
    char directory[256];
    char filename[256];
    char relative_name[96];
    char header[256] = {0};
    int reserved[20] = {0};
    int saved = 0;
    path_node_t *node;

    (void)requester;
    PurgeGame_BuildPath(directory, sizeof(directory), "nodemaps");
#if defined(WIN32) || defined(_WIN32)
    _mkdir(directory);
#else
    mkdir(directory, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH);
#endif
    Com_sprintf(relative_name, sizeof(relative_name), "nodemaps%s%s.crn",
                PURGE_PATH_SEPARATOR_STRING, level.mapname);
    PurgeGame_BuildPath(filename, sizeof(filename), relative_name);
    file = fopen(filename, "wb");
    if (!file) {
        gi.dprintf("Purge Bot: unable to create %s\n", filename);
        return;
    }
    if (fwrite(PURGE_ROUTE_SIGNATURE, sizeof(PURGE_ROUTE_SIGNATURE), 1, file) != 1 ||
        fwrite(header, sizeof(header), 1, file) != 1) {
        fclose(file);
        return;
    }
    for (node = purge_nodes; node; node = node->next) {
        if (node->item) continue;
        memset(reserved, 0, sizeof(reserved));
        if (fwrite(reserved, sizeof(reserved), 1, file) != 1 ||
            fwrite(node->position, sizeof(node->position), 1, file) != 1 ||
            fwrite(&node->flags, sizeof(node->flags), 1, file) != 1) {
            fclose(file);
            return;
        }
        ++saved;
    }
    memset(reserved, 0, sizeof(reserved));
    reserved[0] = 1;
    fwrite(reserved, sizeof(reserved), 1, file);
    fclose(file);
    gi.dprintf("Purge Bot: saved %d route nodes to %s\n", saved,
               relative_name);
}

void PurgeGame_ShowStats(edict_t *requester)
{
    edict_t *bot;

    gi.cprintf(requester, PRINT_MEDIUM,
               "---------- Purge Bots ----------\n");
    for (bot = g_edicts + 1; bot <= g_edicts + game.maxclients; ++bot) {
        if (!bot->inuse || !bot->client || !bot->bot_pers) continue;
        gi.cprintf(requester, PRINT_MEDIUM,
                   "%-15s skill:%d team:%d frags:%d\n",
                   bot->client->pers.netname, bot->bot_pers->skill,
                   bot->bot_pers->team_no, bot->client->resp.score);
    }
    gi.cprintf(requester, PRINT_MEDIUM, "navigation nodes: %d\n",
               purge_node_count);
}
