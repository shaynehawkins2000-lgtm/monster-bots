#ifndef PURGE_GAME_H
#define PURGE_GAME_H

#define PURGE_Q2_VERSION "Purge Bot Q2 1.1"
#define PURGE_Q2_INFO PURGE_Q2_VERSION "\nPurge Bot intelligence for Quake II\n\nUse 'sv addpurgebots <skill> <count>' in the server console."

struct pb_bot;

void PurgeGame_AddBot(const char *name, int skill, const char *skin,
                      int team, const char *model);
void PurgeGame_RemoveBot(const char *name);
void PurgeGame_Init(void);
void PurgeGame_InitGlobals(void);
void PurgeGame_ClientConnect(edict_t *ent);
void PurgeGame_ExitLevel(void);
void PurgeGame_SaveNavigation(edict_t *requester);
void PurgeGame_ShowStats(edict_t *requester);

void PurgeGame_LoadBrainNavigation(struct pb_bot *brain);
unsigned int PurgeGame_NavigationRevision(void);

qboolean PurgeGame_MapCycle(void);
extern char purge_next_map_name[64];

extern cvar_t *bot_skill;
extern cvar_t *bot_skin;
extern cvar_t *bot_model;
extern cvar_t *bot_team;
extern cvar_t *bot_announcements;
extern cvar_t *obituary_msgs;
extern cvar_t *map_cycle;
extern cvar_t *game_path;
extern cvar_t *base_path;
extern cvar_t *no_tech;
extern cvar_t *no_hook;

#endif
