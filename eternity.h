#ifndef ETERNITY_INCLUDED
#define ETERNITY_INCLUDED

/*===================================================================
	Eternity game mode

	A single-player game on a fixed multiplayer level. Multiplayer levels
	have no enemy (.NME) or AI node (.NOD) files, so a node network is
	generated when the level starts and enemies are spawned at run time
	in the areas ( level groups ) the player approaches. Far away enemies
	are removed quietly, so the game can go on indefinitely.
===================================================================*/

#include "main.h"

#define ETERNITY_LEVEL			"storm"		// short name in battle.dat
#define ETERNITY_START_LIVES	5
#define ETERNITY_MAX_LIVES		9
#define ETERNITY_KILLS_PER_WAVE	8
#define ETERNITY_KILLS_PER_LIFE	25

extern bool	EternityMode;		// current single-player game is an Eternity game
extern bool	EternityQuietKill;	// set while an enemy is removed without kill count / drops
extern int	EternityKills;
extern int	EternityWave;

bool EternitySetupGame( void );
bool EternityPreLoadEnemies( int16_t * NextModel );
void EternityStartLevel( void );
void ProcessEternity( void );
int16_t EternityRespawnPos( void );
void EternityEnemyKilled( void );
int EternityNumEnemies( void );
const char * EternityLevelDescription( void );

#ifdef DEBUG_ON
// eternity_test.c: unattended test drive ( -EternityTour )
extern bool EternityTour;
void ProcessEternityTour( void );
#endif

#endif	// ETERNITY_INCLUDED
