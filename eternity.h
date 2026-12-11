#ifndef ETERNITY_INCLUDED
#define ETERNITY_INCLUDED

/*===================================================================
	Eternity game mode

	A single-player game on a multiplayer level. Multiplayer levels
	have no enemy (.NME) or AI node (.NOD) files, so a node network is
	generated when the level starts and enemies are spawned at run time
	in the areas ( level groups ) the player approaches. Far away enemies
	are removed quietly, so the game can go on indefinitely.
===================================================================*/

#include "main.h"

#define ETERNITY_LEVEL			"storm"		// default level, short name in battle.dat
#define ETERNITY_START_LIVES	5
#define ETERNITY_MAX_LIVES		9
#define ETERNITY_KILLS_PER_WAVE	8
#define ETERNITY_KILLS_PER_LIFE	25

// sub-modes
#define ETERNITY_MODE_TIMED		1	// 10 minute rounds, highscores after each round, the game goes on
#define ETERNITY_MODE_SURVIVAL	2	// until all lives are lost, the level rises every 5 minutes
#define ETERNITY_NUM_MODES		2

#define ETERNITY_ROUND_SECONDS	( 10 * 60 )
#define ETERNITY_LEVEL_SECONDS	( 5 * 60 )
#define ETERNITY_MAX_HISCORES	10
#define ETERNITY_SCORES_FILE	"configs\\eternity_scores.txt"

typedef struct
{
	int		Score;
	int		Wave;
	char	Level[ 32 ];
	char	Name[ 32 ];
} ETERNITY_HISCORE;

extern bool	EternityMode;		// current single-player game is an Eternity game
extern bool	EternityQuietKill;	// set while an enemy is removed without kill count / drops
extern int	EternityKills;
extern int	EternityWave;
extern int	EternitySubMode;	// ETERNITY_MODE_*
extern int	EternityScore;

// command line choices ( override the saved ones )
extern int	EternityCmdMode;		// 0 = none
extern char	EternityCmdLevel[ 32 ];	// "" = none
extern int	EternityCmdTimeScale;	// debug: seconds of a round / level are divided by this

struct ENEMY;

bool EternitySetupGame( void );
bool EternityPreLoadEnemies( int16_t * NextModel );
void EternityStartLevel( void );
void ProcessEternity( void );
int16_t EternityRespawnPos( void );
void EternityEnemyKilled( struct ENEMY * Enemy );
int EternityEnemyPoints( u_int16_t Type );
int EternityNumEnemies( void );
const char * EternityLevelDescription( void );
const char * EternityModeName( int Mode );
void EternityNextSubMode( void );
void EternitySaveChoices( void );

// HUD and overlays ( drawn in game )
void EternityDrawHUD( void );
void EternityDrawOverlay( void );

// highscore table
int EternityLoadHiScores( int Mode, ETERNITY_HISCORE * Table );

#ifdef DEBUG_ON
// eternity_test.c: unattended test drive ( -EternityTour )
extern bool EternityTour;
extern int EternityTourDieSecs;
void ProcessEternityTour( void );
#endif

#endif	// ETERNITY_INCLUDED
