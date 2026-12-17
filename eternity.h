#ifndef ETERNITY_INCLUDED
#define ETERNITY_INCLUDED

/*===================================================================
	Eternity game mode

	A single-player game on a multiplayer level. Multiplayer levels
	have no enemy (.NME) or AI node (.NOD) files, so a node network is
	generated when the level starts and enemies are spawned at run time
	in the areas ( level groups ) the player approaches. Far away enemies
	are removed quietly, so the game can go on indefinitely. Lives are
	infinite.
===================================================================*/

#include "main.h"

#define ETERNITY_LEVEL			"storm"		// default level, short name in battle.dat
#define ETERNITY_KILLS_PER_WAVE	8			// rounds mode: the wave rises with kills

// sub-modes
#define ETERNITY_MODE_TIMED		1	// 5 minute rounds, highscores after each round, the game goes on
#define ETERNITY_MODE_LEVELS	2	// 5 minutes of fighting, clear the rest, defeat a biker, next level
#define ETERNITY_NUM_MODES		2

#define ETERNITY_ROUND_SECONDS	( 5 * 60 )
#define ETERNITY_LEVEL_SECONDS	( 5 * 60 )
#define ETERNITY_MAX_HISCORES	10
#define ETERNITY_POOL_TYPES		17			// enemy types that can be spawned
#define ETERNITY_MAX_WEIGHT		10			// chance of a type: 0 ( never ) .. 10
#define ETERNITY_POWER_PODS		5			// power pods lying around in the level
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
extern int	EternityCmdWave;		// debug: start wave / level, 0 = 1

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
void EternityGameLeft( void );
void EternityPlayerRespawned( void );

// chance of each enemy type ( settings menu, saved in the config )
void EternityLoadWeights( void );
void EternitySaveWeights( void );
int EternityGetWeight( int i );
void EternitySetWeight( int i, int Weight );
int EternityDefaultWeight( int i );
u_int16_t EternityPoolType( int i );
const char * EternityPoolName( int i );
void EternityWeightLabel( int i, char * Buf, size_t Size );

// HUD and overlays ( drawn in game )
void EternityDrawHUD( void );
void EternityDrawOverlay( void );

// highscore tables, one per sub-mode and level
int EternityLoadHiScores( int Mode, const char * Level, ETERNITY_HISCORE * Table );

#ifdef DEBUG_ON
// eternity_test.c: unattended test drive ( -EternityTour )
extern bool EternityTour;
extern int EternityTourDieSecs;
void ProcessEternityTour( void );
// enemy pictures for the settings page ( -EternityShowcase )
extern bool EternityShowcase;
void ProcessEternityShowcase( void );
#endif

#endif	// ETERNITY_INCLUDED
