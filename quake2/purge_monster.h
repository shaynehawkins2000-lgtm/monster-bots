#ifndef PURGE_MONSTER_H
#define PURGE_MONSTER_H

void PurgeMonster_Init(void);
void PurgeMonster_ResetLevel(void);
void PurgeMonster_Shutdown(void);
void PurgeMonster_Spawn(edict_t *self);
void PurgeMonster_Destroy(edict_t *self);
void PurgeMonster_Think(edict_t *self);
qboolean PurgeMonster_Walk(edict_t *self, float distance);
qboolean PurgeMonster_Run(edict_t *self, float distance);

#endif
