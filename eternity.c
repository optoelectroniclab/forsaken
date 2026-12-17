/*===================================================================
	eternity.c : Eternity game mode

	- a single-player game ( STATUS_SinglePlayer ) on a multiplayer level
	  chosen in the menu ( default ETERNITY_LEVEL );
	- sub-modes: 5 minute rounds with a highscore table after each round,
	  or levels: 5 minutes of fighting, then the remaining enemies must be
	  destroyed and a biker defeated to reach the next level; lives are
	  infinite; enemies give points by their strength and drop shield;
	- one highscore table per sub-mode and level;
	- multiplayer levels have no .NOD, so the AI node network is generated
	  from start positions, pickup positions, portals and group centres;
	- an area is a level group: when the player is in group G, G and the
	  groups connected to G are "approached" and get enemies, placed out
	  of the player's sight;
	- enemies in far away areas are removed quietly ( no kill count, no
	  pickups ), so the enemy slots never run out;
	- the wave ( rounds: 1 + kills / ETERNITY_KILLS_PER_WAVE, levels: the level )
	  raises the number of enemies and unlocks tougher types; rounds mode
	  has no bikers.
===================================================================*/
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "main.h"
#include "new3d.h"
#include "quat.h"
#include "mload.h"
#include "compobjects.h"
#include "bgobjects.h"
#include "object.h"
#include "node.h"
#include "networking.h"
#include "ships.h"
#include "text.h"
#include "pickups.h"
#include "enemies.h"
#include "ai.h"
#include "visi.h"
#include "bsp.h"
#include "title.h"
#include "util.h"
#include "oct2.h"
#include "primary.h"
#include "eternity.h"
#include "render.h"
#include "sfx.h"
#include "file.h"
#include "lua_config.h"

/*===================================================================
		Externals
===================================================================*/
extern	MLOADHEADER		Mloadheader;
extern	float			framelag;
extern	ENEMY		*	FirstEnemyUsed;
extern	ENEMY_TYPES		EnemyTypes[ MAX_ENEMY_TYPES ];
extern	NODENETWORKHEADER	NodeNetworkHeader;
extern	NODE		*	NodeInGroup[ MAXGROUPS ];
extern	u_int16_t		num_start_positions;
extern	GAMESTARTPOS	StartPositions[ MAXSTARTPOSITIONS ];
extern	REGENPOINT	*	RegenPoints;
extern	int16_t			NumRegenPoints;
extern	int16_t			Lives;
extern	int16_t			NumLevels;
extern	int16_t			NumInitEnemies;
extern	LIST			LevelList;
extern	int				SystemMessageColour;
extern	int				InGameMenuColour;
extern	int				FontHeight;
extern	int				FontWidth;
extern	int16_t			LevelNum;
extern	char			biker_name[];
extern	float			Start_Shield;
extern	float			Start_Hull;
extern	render_info_t	render_info;
extern	VECTOR			Forward;
extern	int16_t			NumPickupType[ MAXPICKUPTYPES ];
bool InitLevels( char * levels_list );

/*===================================================================
		Defines
===================================================================*/
#define	ETERNITY_TICK				( 30.0F )			// spawner runs every 0.5 s ( 60 Hz units )
#define	ETERNITY_START_DELAY		( 3.0F * 60.0F )	// grace time after ( re )spawning
#define	ETERNITY_DESPAWN_TIME		( 15.0F * 60.0F )	// time in a far away area before removal
#define	ETERNITY_CLEAR_DESPAWN_SECS	60					// levels: same while the rest must be destroyed ( stuck enemies )
#define	ETERNITY_BIKER_POINTS		1000				// levels: bonus per level for the biker
#define	ETERNITY_RESPAWN_POD_DIST	( 3.0F * SHIP_RADIUS )	// power pod in front of the respawned player
#define	ETERNITY_RESPAWN_POD_LIFE	( 30.0F * 60.0F )
#define	ETERNITY_POD_CHECK			( 5.0F * 60.0F )	// how often missing power pods are added
#define	ETERNITY_MIN_SPAWN_DIST		( 16.0F * SHIP_RADIUS )
#define	ETERNITY_MIN_ENEMY_DIST		( 3.0F * SHIP_RADIUS )
#define	ETERNITY_OPEN_SPAWN_DIST	( 6.0F * SHIP_RADIUS )	// open levels: absolute minimum distance
#define	ETERNITY_OPEN_SPAWN_FRAC	0.6F					// open levels: at least this part of the farthest node distance
#define	ETERNITY_OPEN_LEVEL_GROUPS	3					// levels with this few groups are "open"
#define	ETERNITY_MAX_SPAWN_PER_TICK	2
#define	ETERNITY_MAX_CANDIDATES		( 700 )
#define	ETERNITY_NODE_MERGE_DIST	( 2.0F * SHIP_RADIUS )
#define	ETERNITY_PORTAL_PUSH		( 3.0F * SHIP_RADIUS )
#define	ETERNITY_LINK_RADIUS		( 0.5F * SHIP_RADIUS )
#define	ETERNITY_MAX_LINK_DIST		( 12000.0F * GLOBAL_SCALE )
#define	ETERNITY_GRID_PER_GROUP		( 12.0F )			// about this many grid points per group
#define	ETERNITY_GRID_MIN_SPACING	( 8.0F * SHIP_RADIUS )

/*===================================================================
		Globals
===================================================================*/
bool	EternityMode = false;
bool	EternityQuietKill = false;
int		EternityKills = 0;
int		EternityWave = 1;
int		EternitySubMode = ETERNITY_MODE_TIMED;
int		EternityScore = 0;

int		EternityCmdMode = 0;
char	EternityCmdLevel[ 32 ] = "";
int		EternityCmdTimeScale = 1;
int		EternityCmdWave = 0;

static	float	TickTimer;
static	float	StartDelay;
static	float	AreaCooldown[ MAXGROUPS ];
static	float	FarTime[ MAXENEMIES ];
static	float	GameTime;			// 60 Hz units since the start of the round ( timed ) or level ( levels )
static	int		RoundNum;			// timed: current round, 1..
static	int		Deaths;
static	bool	WasAlive;
static	bool	ScoreRecorded;		// levels: the score was recorded when the game was left

// levels mode
#define	PHASE_FIGHT		0			// enemies are spawned
#define	PHASE_CLEAR		1			// time is up: destroy the remaining enemies
#define	PHASE_BIKER		2			// defeat the biker for the next level
static	int		LevelPhase;
static	ENEMY *	Biker;				// the biker of PHASE_BIKER, NULL while not spawned
static	bool	BikerAnnounced;		// message shown once per level, not when a far biker is brought back

// highscore overlay
static	float	OverlayTime;		// > 0: table is shown ( 60 Hz units )
static	int		OverlayMode;
static	int		OverlayRank;		// row of the new entry, -1 none
static	int		OverlayScore;
static	int		OverlayRound;
static	ETERNITY_HISCORE	OverlayTable[ ETERNITY_MAX_HISCORES ];
static	int		OverlayCount;

#define	ETERNITY_OVERLAY_TIME	( 12.0F * 60.0F )

typedef struct
{
	u_int16_t	Type;
	int			MinWave;
	int			Weight;			// default chance, the player's choice is in EternityWeight
	bool		Biker;			// not in rounds mode; levels: also the end-of-level opponent
	const char *	Name;		// settings menu and config key
} ETERNITY_POOL;

// flying and crawling AI only: turrets need wall mounts, bosses and leaders are left out
static const ETERNITY_POOL EternityPool[] = {
	{ ENEMY_Hunter,			1, 4, false, "hunter" },
	{ ENEMY_SnubBot,		1, 4, false, "snubbot" },
	{ ENEMY_AirMoble,		1, 3, false, "airmoble" },
	{ ENEMY_LazerBot,		1, 3, false, "lazerbot" },
	{ ENEMY_Swarm,			2, 3, false, "swarm" },
	{ ENEMY_Shade,			2, 2, false, "shade" },
	{ ENEMY_Supressor,		3, 3, false, "supressor" },
	{ ENEMY_Legz,			3, 2, false, "legz" },
	{ ENEMY_MineLayer,		4, 1, false, "minelayer" },
	{ ENEMY_Mekton,			4, 2, false, "mekton" },
	{ ENEMY_Bike_Beard,		4, 1, true, "beard" },
	{ ENEMY_Bike_LAJay,		4, 1, true, "lajay" },
	{ ENEMY_Bike_ExCop,		5, 1, true, "excop" },
	{ ENEMY_Bike_Foetoid,	5, 1, true, "foetoid" },
	{ ENEMY_GuardBot,		6, 1, false, "guardbot" },
	{ ENEMY_Bike_HK5,		6, 1, true, "hk5" },
	{ ENEMY_Bike_Cerbero,	7, 1, true, "cerbero" },
};
#define	ETERNITY_POOL_SIZE	( (int) ( sizeof( EternityPool ) / sizeof( EternityPool[ 0 ] ) ) )
typedef char ETERNITY_POOL_SIZE_CHECK[ ( ETERNITY_POOL_SIZE == ETERNITY_POOL_TYPES ) ? 1 : -1 ];

// chance of each pool type ( settings menu, config "EternityWeight_<name>" ), -1: not loaded yet
static int EternityWeight[ ETERNITY_POOL_TYPES ] = { -1 };

/*===================================================================
	Enemy chances: one weight per pool type, 0..ETERNITY_MAX_WEIGHT
===================================================================*/
static void WeightKey( int i, char * Key, size_t Size )
{
	snprintf( Key, Size, "EternityWeight_%s", EternityPool[ i ].Name );
}

void EternityLoadWeights( void )
{
	int i, w;
	char Key[ 64 ];

	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
	{
		WeightKey( i, Key, sizeof( Key ) );
		w = config_get_int( Key, EternityPool[ i ].Weight );
		if( w < 0 ) w = 0;
		if( w > ETERNITY_MAX_WEIGHT ) w = ETERNITY_MAX_WEIGHT;
		EternityWeight[ i ] = w;
	}
}

void EternitySaveWeights( void )
{
	int i;
	char Key[ 64 ];

	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
	{
		WeightKey( i, Key, sizeof( Key ) );
		config_set_int( Key, EternityWeight[ i ] );
	}
	config_save();
}

int EternityGetWeight( int i )
{
	if( ( i < 0 ) || ( i >= ETERNITY_POOL_SIZE ) ) return 0;
	if( EternityWeight[ 0 ] < 0 ) EternityLoadWeights();
	return EternityWeight[ i ];
}

void EternitySetWeight( int i, int Weight )
{
	if( ( i < 0 ) || ( i >= ETERNITY_POOL_SIZE ) ) return;
	if( EternityWeight[ 0 ] < 0 ) EternityLoadWeights();
	if( Weight < 0 ) Weight = 0;
	if( Weight > ETERNITY_MAX_WEIGHT ) Weight = ETERNITY_MAX_WEIGHT;
	EternityWeight[ i ] = Weight;
}

u_int16_t EternityPoolType( int i )
{
	return ( ( i >= 0 ) && ( i < ETERNITY_POOL_SIZE ) ) ? EternityPool[ i ].Type : EternityPool[ 0 ].Type;
}

const char * EternityPoolName( int i )
{
	return ( ( i >= 0 ) && ( i < ETERNITY_POOL_SIZE ) ) ? EternityPool[ i ].Name : "";
}

int EternityDefaultWeight( int i )
{
	return ( ( i >= 0 ) && ( i < ETERNITY_POOL_SIZE ) ) ? EternityPool[ i ].Weight : 0;
}

// menu label: name, first wave, biker note
void EternityWeightLabel( int i, char * Buf, size_t Size )
{
	if( ( i < 0 ) || ( i >= ETERNITY_POOL_SIZE ) ) { if( Size ) Buf[ 0 ] = 0; return; }
	snprintf( Buf, Size, "%s%s  w%d", EternityPool[ i ].Name, EternityPool[ i ].Biker ? " *" : "",
			  EternityPool[ i ].MinWave );
}

/*===================================================================
	Procedure	:	Select the Eternity level and reset the game state
				:	( called from the menu or the -Eternity quick start )
	Output		:	bool	false if the level is not installed
===================================================================*/
static int16_t FindLevel( const char * Name )
{
	int16_t i;

	for( i = 0; i < NumLevels; i++ )
	{
		if( !strcasecmp( ShortLevelNames[ i ], Name ) )
			return i;
	}
	return -1;
}

bool EternitySetupGame( void )
{
	int16_t i;
	char	Name[ 32 ];

	EternityMode = false;
	if( !InitLevels( MULTIPLAYER_LEVELS ) || ( NumLevels <= 0 ) )
		return false;
	EternityLoadWeights();

	// level: command line, last played, default, first multiplayer level
	if( EternityCmdLevel[ 0 ] )
		strncpy( Name, EternityCmdLevel, sizeof( Name ) - 1 );
	else
		config_get_strncpy( Name, sizeof( Name ), "EternityLevel", ETERNITY_LEVEL );
	Name[ sizeof( Name ) - 1 ] = 0;
	i = FindLevel( Name );
	if( i < 0 ) i = FindLevel( ETERNITY_LEVEL );
	if( i < 0 )
	{
		DebugPrintf( "Eternity: level %s not found in %s, using %s\n", Name, MULTIPLAYER_LEVELS, ShortLevelNames[ 0 ] );
		i = 0;
	}

	EternitySubMode = EternityCmdMode ? EternityCmdMode : config_get_int( "EternityMode", ETERNITY_MODE_TIMED );
	if( ( EternitySubMode < 1 ) || ( EternitySubMode > ETERNITY_NUM_MODES ) )
		EternitySubMode = ETERNITY_MODE_TIMED;

	NewLevelNum = i;
	LevelList.selected_item = i;
	Lives = 1;					// unused: lives are infinite
	EternityMode = true;
	EternityKills = 0;
	EternityWave = 1;
	if( EternityCmdWave > 1 )
	{
		EternityWave = EternityCmdWave;
		if( EternitySubMode == ETERNITY_MODE_TIMED )
			EternityKills = ( EternityWave - 1 ) * ETERNITY_KILLS_PER_WAVE;
	}
	EternityScore = 0;
	GameTime = 0.0F;
	RoundNum = 1;
	Deaths = 0;
	WasAlive = false;
	ScoreRecorded = false;
	LevelPhase = PHASE_FIGHT;
	Biker = NULL;
	OverlayTime = 0.0F;
	return true;
}

const char * EternityModeName( int Mode )
{
	return ( Mode == ETERNITY_MODE_LEVELS ) ? "levels" : "5 minute rounds";
}

const char * EternityLevelDescription( void )
{
	if( EternitySubMode == ETERNITY_MODE_LEVELS )
		return "Fight for 5 minutes, then destroy the remaining enemies and defeat a biker to reach the next level. "
			   "Lives are infinite. Your score is recorded when you leave the game.";
	return "Score as many points as you can in 5 minutes. After each round the highscores are shown, "
		   "your health is restored and the next round starts at once. Lives are infinite.";
}

void EternityNextSubMode( void )
{
	EternitySubMode = ( EternitySubMode % ETERNITY_NUM_MODES ) + 1;
	EternitySaveChoices();
}

// remember sub-mode and level for the next game
void EternitySaveChoices( void )
{
	config_set_int( "EternityMode", EternitySubMode );
	if( ( NewLevelNum >= 0 ) && ( NewLevelNum < NumLevels ) )
		config_set_str( "EternityLevel", ShortLevelNames[ NewLevelNum ] );
	config_save();
}

/*===================================================================
	Points for destroying an enemy: by its strength ( shield )
===================================================================*/
int EternityEnemyPoints( u_int16_t Type )
{
	int Points;

	if( Type >= MAX_ENEMY_TYPES ) return 10;
	Points = 10 * ( ( EnemyTypes[ Type ].Shield + 4 ) / 8 );
	if( Points < 10 ) Points = 10;
	return Points;
}

/*===================================================================
	Highscores: one table per sub-mode and level in ETERNITY_SCORES_FILE,
	one line per entry: <mode> <score> <wave> <level> <name>
===================================================================*/
static bool ParseHiScore( const char * Line, int * Mode, ETERNITY_HISCORE * e )
{
	int		Used = 0;
	char *	p;

	memset( e, 0, sizeof( *e ) );
	if( sscanf( Line, "%d %d %d %31s %n", Mode, &e->Score, &e->Wave, e->Level, &Used ) < 4 ) return false;
	if( Used <= 0 ) return false;
	strncpy( e->Name, Line + Used, sizeof( e->Name ) - 1 );
	for( p = e->Name; *p; p++ )
	{
		if( ( *p == '\r' ) || ( *p == '\n' ) ) { *p = 0; break; }
	}
	return true;
}

int EternityLoadHiScores( int Mode, const char * Level, ETERNITY_HISCORE * Table )
{
	FILE *	f;
	char	Line[ 256 ];
	int		n = 0, m, i;
	ETERNITY_HISCORE	e;

	f = file_open( ETERNITY_SCORES_FILE, "r" );
	if( !f ) return 0;
	while( fgets( Line, sizeof( Line ), f ) )
	{
		if( !ParseHiScore( Line, &m, &e ) ) continue;
		if( ( m != Mode ) || strcasecmp( e.Level, Level ) ) continue;
		// keep sorted, highest first
		for( i = n; ( i > 0 ) && ( Table[ i - 1 ].Score < e.Score ); i-- )
		{
			if( i < ETERNITY_MAX_HISCORES ) Table[ i ] = Table[ i - 1 ];
		}
		if( i < ETERNITY_MAX_HISCORES )
		{
			Table[ i ] = e;
			if( n < ETERNITY_MAX_HISCORES ) n++;
		}
	}
	fclose( f );
	return n;
}

static const char * CurrentLevelName( void )
{
	if( ( LevelNum >= 0 ) && ( LevelNum < NumLevels ) ) return ShortLevelNames[ LevelNum ];
	return "?";
}

// rewrite the score file: the lines of the other tables unchanged, then Table
static void SaveHiScores( int Mode, const char * Level, ETERNITY_HISCORE * Table, int Count )
{
	FILE *	f;
	char *	Old = NULL;
	long	Size = 0;
	char *	Line;
	char *	Next;
	int		m, j;
	ETERNITY_HISCORE	e;

	f = file_open( ETERNITY_SCORES_FILE, "rb" );
	if( f )
	{
		fseek( f, 0, SEEK_END );
		Size = ftell( f );
		fseek( f, 0, SEEK_SET );
		if( Size > 0 )
		{
			Old = (char *) malloc( (size_t) Size + 1 );
			if( Old ) Old[ fread( Old, 1, (size_t) Size, f ) ] = 0;
		}
		fclose( f );
	}

	f = file_open( ETERNITY_SCORES_FILE, "w" );
	if( !f )
	{
		DebugPrintf( "Eternity: unable to write %s\n", ETERNITY_SCORES_FILE );
		free( Old );
		return;
	}
	for( Line = Old; Line && *Line; Line = Next )
	{
		Next = strchr( Line, '\n' );
		if( Next ) *Next++ = 0;
		if( !ParseHiScore( Line, &m, &e ) ) continue;
		if( ( m == Mode ) && !strcasecmp( e.Level, Level ) ) continue;
		fprintf( f, "%d %d %d %s %s\n", m, e.Score, e.Wave, e.Level, e.Name );
	}
	for( j = 0; j < Count; j++ )
		fprintf( f, "%d %d %d %s %s\n", Mode, Table[ j ].Score, Table[ j ].Wave, Level, Table[ j ].Name );
	fclose( f );
	free( Old );
}

// insert Score into the table of the current sub-mode and level, returns the row or -1
static int RecordScore( int Score )
{
	ETERNITY_HISCORE	Table[ ETERNITY_MAX_HISCORES ];
	int		Count, i, j, n, Rank = -1;
	int		m = EternitySubMode;
	const char *	Level = CurrentLevelName();
	ETERNITY_HISCORE	e;

	memset( Table, 0, sizeof( Table ) );
	Count = EternityLoadHiScores( m, Level, Table );

	if( Score > 0 )
	{
		for( i = 0; i < Count; i++ )
		{
			if( Score > Table[ i ].Score ) break;
		}
		if( i < ETERNITY_MAX_HISCORES )
		{
			memset( &e, 0, sizeof( e ) );
			e.Score = Score;
			e.Wave = EternityWave;
			strncpy( e.Level, Level, sizeof( e.Level ) - 1 );
			strncpy( e.Name, biker_name[ 0 ] ? biker_name : "player", sizeof( e.Name ) - 1 );
			n = ( Count < ETERNITY_MAX_HISCORES ) ? Count + 1 : ETERNITY_MAX_HISCORES;
			for( j = n - 1; j > i; j-- ) Table[ j ] = Table[ j - 1 ];
			Table[ i ] = e;
			Count = n;
			Rank = i;
			SaveHiScores( m, Level, Table, Count );
		}
	}

	// the overlay shows this table
	OverlayMode = m;
	OverlayCount = Count;
	memcpy( OverlayTable, Table, sizeof( OverlayTable ) );
	OverlayRank = Rank;
	OverlayScore = Score;
	OverlayRound = RoundNum;

	DebugPrintf( "Eternity: %s on %s score %d ( round %d, wave %d ) -> %s\n", EternityModeName( m ), Level, Score, RoundNum,
		EternityWave, ( Rank >= 0 ) ? "highscore" : "no highscore" );
	if( Rank >= 0 )
	{
		DebugPrintf( "Eternity: new highscore, rank %d of %d\n", Rank + 1, Count );
		PlaySfx( SFX_BIKER_VP, 1.0F );	// acknowledging speech of the player's biker
	}
	return Rank;
}

/*===================================================================
	Timers: round end ( timed ) and level time ( levels )
===================================================================*/
static float SecondsScaled( int Seconds )
{
	int Scale = ( EternityCmdTimeScale > 0 ) ? EternityCmdTimeScale : 1;
	return (float) Seconds * 60.0F / (float) Scale;
}

static void RestoreHealth( OBJECT * Player )
{
	GLOBALSHIP * Ship = &Ships[ WhoIAm ];

	if( Player->Mode != NORMAL_MODE ) return;
	if( Ship->Object.Shield < Start_Shield ) Ship->Object.Shield = Start_Shield;
	if( Ship->Object.Hull < Start_Hull ) Ship->Object.Hull = Start_Hull;
}

static void EndRound( OBJECT * Player )
{
	RecordScore( EternityScore );
	OverlayTime = ETERNITY_OVERLAY_TIME;
	AddColourMessageToQue( SystemMessageColour, "ROUND %d OVER - SCORE %d", RoundNum, EternityScore );

	// next round at once: health restored, inventory kept
	RoundNum++;
	EternityScore = 0;
	GameTime = 0.0F;
	RestoreHealth( Player );
	DebugPrintf( "Eternity: round %d started, shield %.0f hull %.0f\n", RoundNum, Ships[ WhoIAm ].Object.Shield, Ships[ WhoIAm ].Object.Hull );
}

static void UpdateTimers( OBJECT * Player )
{
	int i;

	if( OverlayTime > 0.0F ) OverlayTime -= framelag;

	if( EternitySubMode == ETERNITY_MODE_TIMED )
	{
		GameTime += framelag;
		if( GameTime >= SecondsScaled( ETERNITY_ROUND_SECONDS ) )
			EndRound( Player );
		return;
	}

	// levels: the time runs only while fighting
	if( LevelPhase != PHASE_FIGHT ) return;
	GameTime += framelag;
	if( GameTime < SecondsScaled( ETERNITY_LEVEL_SECONDS ) ) return;

	LevelPhase = PHASE_CLEAR;
	for( i = 0; i < MAXENEMIES; i++ ) FarTime[ i ] = 0.0F;
	AddColourMessageToQue( SystemMessageColour, "TIME UP - DESTROY THE REMAINING %d ENEMIES", EternityNumEnemies() );
	DebugPrintf( "Eternity: level %d time up, %d enemies remaining\n", EternityWave, EternityNumEnemies() );
}

static void NextLevel( void )
{
	int i;

	EternityScore += ETERNITY_BIKER_POINTS * EternityWave;
	AddColourMessageToQue( SystemMessageColour, "LEVEL %d COMPLETE - BONUS %d", EternityWave, ETERNITY_BIKER_POINTS * EternityWave );
	DebugPrintf( "Eternity: level %d complete, score %d\n", EternityWave, EternityScore );
	EternityWave++;
	LevelPhase = PHASE_FIGHT;
	Biker = NULL;
	GameTime = 0.0F;
	for( i = 0; i < MAXGROUPS; i++ ) AreaCooldown[ i ] = 0.0F;
	StartDelay = ETERNITY_START_DELAY;
	AddColourMessageToQue( SystemMessageColour, "ETERNITY LEVEL %d", EternityWave );
}

/*===================================================================
	Procedure	:	The game is left ( quit to the menu or the program ):
				:	levels mode records the score of the game
===================================================================*/
void EternityGameLeft( void )
{
	if( !EternityMode || ( EternitySubMode != ETERNITY_MODE_LEVELS ) || ScoreRecorded ) return;
	ScoreRecorded = true;
	RecordScore( EternityScore );
}

/*===================================================================
	Procedure	:	The player respawned: a power pod close by, in front
===================================================================*/
void EternityPlayerRespawned( void )
{
	OBJECT *	Player = &Ships[ WhoIAm ].Object;
	MATRIX		Mat;
	VECTOR		Dir, Pos;
	float		Dist;
	u_int16_t	i;

	if( !EternityMode ) return;
	if( Player->PowerLevel >= ( MAXPOWERLEVELS - 1 ) ) return;	// cannot use it

	QuatToMatrix( &Player->Quat, &Mat );
	ApplyMatrix( &Mat, &Forward, &Dir );
	NormaliseVector( &Dir );

	// in front of the player, closer if a wall is in the way
	for( Dist = ETERNITY_RESPAWN_POD_DIST; Dist > 0.0F; Dist -= SHIP_RADIUS )
	{
		Pos.x = Player->Pos.x + Dir.x * Dist;
		Pos.y = Player->Pos.y + Dir.y * Dist;
		Pos.z = Player->Pos.z + Dir.z * Dist;
		if( PointInsideSkin( &Pos, Player->Group ) ) break;
	}
	if( Dist <= 0.0F ) Pos = Player->Pos;

	i = InitOnePickup( &Pos, Player->Group, &Dir, 0.0F, PICKUP_PowerPod, (u_int16_t) -1, ++Ships[ WhoIAm ].PickupIdCount,
					   -1, false, ETERNITY_RESPAWN_POD_LIFE, (u_int16_t) -1 );
	DebugPrintf( "Eternity: respawn power pod %s, %.0f in front, power level %d\n",
		( ( i != (u_int16_t) -1 ) && ( i != (u_int16_t) -2 ) ) ? "placed" : "NOT placed", Dist, Player->PowerLevel );
}

/*===================================================================
	Procedure	:	Levels with few pickup points cannot hold ETERNITY_POWER_PODS
					pods: add the missing ones at random nodes, out of sight
===================================================================*/
static void AddMissingPowerPods( OBJECT * Player )
{
	static float	Wait = ETERNITY_POD_CHECK;
	NODE *			Node;
	VECTOR			Dir = { 0.0F, 0.0F, 0.0F };
	int				n, Tries;

	Wait -= framelag;
	if( Wait > 0.0F ) return;
	Wait = ETERNITY_POD_CHECK;
	if( ( NumPickupType[ PICKUP_PowerPod ] + Player->PowerLevel ) >= ETERNITY_POWER_PODS ) return;
	if( NodeNetworkHeader.NumOfNodes <= 0 ) return;

	for( Tries = 0; Tries < 16; Tries++ )
	{
		n = Random_Range( (u_int16_t) NodeNetworkHeader.NumOfNodes );
		Node = &NodeNetworkHeader.FirstNode[ n ];
		if( ( Node->Group < 0 ) || ( Node->Group >= Mloadheader.num_groups ) ) continue;
		if( !PointInsideSkin( &Node->Pos, (u_int16_t) Node->Group ) ) continue;
		if( DistanceVector2Vector( &Node->Pos, &Player->Pos ) < ETERNITY_RESPAWN_POD_DIST ) continue;
		// out of sight if possible ( open levels: everything is in sight )
		if( ( Tries < 8 ) && AI_ClearLOS( &Player->Pos, Player->Group, &Node->Pos ) ) continue;
		InitOnePickup( &Node->Pos, (u_int16_t) Node->Group, &Dir, 0.0F, PICKUP_PowerPod, (u_int16_t) -1,
					   ++Ships[ WhoIAm ].PickupIdCount, -1, false, -1.0F, (u_int16_t) -1 );
		DebugPrintf( "Eternity: power pod added at node %d in group %d ( %d in the level )\n",
					 n, Node->Group, NumPickupType[ PICKUP_PowerPod ] );
		return;
	}
	DebugPrintf( "Eternity: no node found for a power pod ( %d nodes )\n", (int) NodeNetworkHeader.NumOfNodes );
}

/*===================================================================
	HUD lines at the top left
===================================================================*/
void EternityDrawHUD( void )
{
	char	Buf[ 64 ];
	int		Secs;

	if( !EternityMode ) return;

	Print4x5Text( "DEATHS", 8, FontHeight, 2 );
	snprintf( Buf, sizeof( Buf ), "%d", Deaths );
	Print4x5Text( Buf, 8 + ( 8 * FontWidth ), FontHeight, 1 );

	Print4x5Text( "SCORE", 8, FontHeight * 2, 2 );
	snprintf( Buf, sizeof( Buf ), "%d", EternityScore );
	Print4x5Text( Buf, 8 + ( 8 * FontWidth ), FontHeight * 2, 1 );

	if( EternitySubMode == ETERNITY_MODE_TIMED )
	{
		Secs = (int) ( ( SecondsScaled( ETERNITY_ROUND_SECONDS ) - GameTime ) / 60.0F + 0.999F );
		if( Secs < 0 ) Secs = 0;
		Print4x5Text( "TIME", 8, FontHeight * 3, 2 );
		snprintf( Buf, sizeof( Buf ), "%d:%02d  ROUND %d", Secs / 60, Secs % 60, RoundNum );
	}
	else if( LevelPhase == PHASE_FIGHT )
	{
		Secs = (int) ( ( SecondsScaled( ETERNITY_LEVEL_SECONDS ) - GameTime ) / 60.0F + 0.999F );
		if( Secs < 0 ) Secs = 0;
		Print4x5Text( "TIME", 8, FontHeight * 3, 2 );
		snprintf( Buf, sizeof( Buf ), "%d:%02d  LEVEL %d", Secs / 60, Secs % 60, EternityWave );
	}
	else if( LevelPhase == PHASE_CLEAR )
	{
		Print4x5Text( "LEFT", 8, FontHeight * 3, 2 );
		snprintf( Buf, sizeof( Buf ), "%d ENEMIES  LEVEL %d", EternityNumEnemies(), EternityWave );
	}
	else
	{
		Print4x5Text( "BIKER", 8, FontHeight * 3, 2 );
		snprintf( Buf, sizeof( Buf ), "%s  LEVEL %d", Biker ? "DEFEAT HIM" : "COMING", EternityWave );
	}
	Print4x5Text( Buf, 8 + ( 8 * FontWidth ), FontHeight * 3, 1 );
}

/*===================================================================
	Highscore table overlay after a round ( in-game menu font and colour )
===================================================================*/
void EternityDrawOverlay( void )
{
	char	Buf[ 96 ];
	int		y, i, Col, Line;

	if( !EternityMode || ( OverlayTime <= 0.0F ) ) return;

	Line = FontHeight + 2;
	y = ( render_info.window_size.cy >> 1 ) - ( Line * 8 );

	snprintf( Buf, sizeof( Buf ), "ETERNITY %s - ROUND %d OVER - SCORE %d", CurrentLevelName(), OverlayRound, OverlayScore );
	CenterPrint4x5Text( Buf, y, InGameMenuColour );
	y += Line;

	if( OverlayRank >= 0 )
	{
		snprintf( Buf, sizeof( Buf ), "NEW HIGHSCORE - RANK %d", OverlayRank + 1 );
		CenterPrint4x5Text( Buf, y, 1 );
	}
	y += Line * 2;

	snprintf( Buf, sizeof( Buf ), "%-3s %-16s %7s %5s", "", "NAME", "SCORE", "WAVE" );
	CenterPrint4x5Text( Buf, y, InGameMenuColour );
	y += Line;

	if( !OverlayCount )
	{
		CenterPrint4x5Text( "NO HIGHSCORES YET", y, InGameMenuColour );
		return;
	}
	for( i = 0; i < OverlayCount; i++ )
	{
		char Num[ 8 ];
		snprintf( Num, sizeof( Num ), "%d.", i + 1 );
		snprintf( Buf, sizeof( Buf ), "%-3s %-16.16s %7d %5d", Num, OverlayTable[ i ].Name,
				  OverlayTable[ i ].Score, OverlayTable[ i ].Wave );
		Col = ( i == OverlayRank ) ? 1 : InGameMenuColour;
		CenterPrint4x5Text( Buf, y, Col );
		y += Line;
	}
}

/*===================================================================
	Procedure	:	Register the models of the enemy pool
				:	( replaces the .NME preload of single-player levels )
	Input		:	int16_t * NextModel	next free model slot ( updated )
===================================================================*/
bool EternityPreLoadEnemies( int16_t * NextModel )
{
	int i;

	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
	{
		if( !PreLoadEnemyTypeModel( EternityPool[ i ].Type, NextModel ) )
		{
			Msg( "Eternity: unable to preload enemy type %d\n", EternityPool[ i ].Type );
			return false;
		}
		DebugPrintf( "Eternity: %s from wave %d, shield %d, %d points, chance %d\n", EnemyTypes[ EternityPool[ i ].Type ].ModelFilename,
			EternityPool[ i ].MinWave, EnemyTypes[ EternityPool[ i ].Type ].Shield, EternityEnemyPoints( EternityPool[ i ].Type ),
			EternityGetWeight( i ) );
	}
	NumInitEnemies = 0;
	return true;
}

/*===================================================================
	Node network generation
===================================================================*/
static VECTOR		CandPos[ ETERNITY_MAX_CANDIDATES ];
static u_int16_t	CandGroup[ ETERNITY_MAX_CANDIDATES ];
static int			NumCand;

static void AddCandidate( VECTOR * Pos, u_int16_t Group )
{
	int i;
	u_int16_t g;

	if( NumCand >= ETERNITY_MAX_CANDIDATES ) return;
	if( Group >= Mloadheader.num_groups ) return;

	if( !PointInsideSkin( Pos, Group ) )
	{
		for( g = 0; g < Mloadheader.num_groups; g++ )
		{
			if( PointInsideSkin( Pos, g ) ) break;
		}
		if( g == Mloadheader.num_groups ) return;
		Group = g;
	}

	for( i = 0; i < NumCand; i++ )
	{
		if( ( CandGroup[ i ] == Group ) && ( DistanceVector2Vector( &CandPos[ i ], Pos ) < ETERNITY_NODE_MERGE_DIST ) )
			return;
	}
	CandPos[ NumCand ] = *Pos;
	CandGroup[ NumCand ] = Group;
	NumCand++;
}

// number of separate pieces of the level when only portals connect groups
// ( pieces joined by teleports only stay separate in the node network too )
static int CountGroupPieces( void )
{
	u_int16_t	Stack[ MAXGROUPS ];
	bool		Seen[ MAXGROUPS ];
	int			sp, Pieces = 0, i;
	u_int16_t	g, s;
	GROUPLIST *	Connected;

	for( g = 0; g < Mloadheader.num_groups; g++ ) Seen[ g ] = false;
	for( s = 0; s < Mloadheader.num_groups; s++ )
	{
		if( Seen[ s ] ) continue;
		Pieces++;
		sp = 0;
		Seen[ s ] = true;
		Stack[ sp++ ] = s;
		while( sp )
		{
			g = Stack[ --sp ];
			Connected = ConnectedGroups( g );
			for( i = 0; i < Connected->groups; i++ )
			{
				if( !Seen[ Connected->group[ i ] ] )
				{
					Seen[ Connected->group[ i ] ] = true;
					Stack[ sp++ ] = Connected->group[ i ];
				}
			}
		}
	}
	return Pieces;
}

static void GenerateNodes( void )
{
	int			i;
	u_int16_t	g, p;
	VECTOR		Pos, Dir;
	LVLGROUP *	Grp;
	float		Side;

	NumCand = 0;

	for( i = 0; i < num_start_positions; i++ )
		AddCandidate( &StartPositions[ i ].Pos, StartPositions[ i ].Group );

	for( i = 0; i < NumRegenPoints; i++ )
		AddCandidate( &RegenPoints[ i ].Pos, (u_int16_t) RegenPoints[ i ].Group );

	for( g = 0; g < Mloadheader.num_groups; g++ )
	{
		Grp = &Mloadheader.Group[ g ];

		Pos.x = Grp->center.x; Pos.y = Grp->center.y; Pos.z = Grp->center.z;
		AddCandidate( &Pos, g );

		// portal centroids, pushed into the group along the portal normal, so the
		// points on both sides of a portal see each other through the opening
		for( p = 0; p < Grp->num_portals; p++ )
		{
			PORTAL * Portal = &Grp->Portal[ p ];
			bool Placed = false;

			if( Portal->num_polys_in_portal )
			{
				for( Side = 1.0F; ( Side > -2.0F ) && !Placed; Side -= 2.0F )
				{
					Pos.x = Portal->centroid.x + Side * Portal->Poly[ 0 ].nx * ETERNITY_PORTAL_PUSH;
					Pos.y = Portal->centroid.y + Side * Portal->Poly[ 0 ].ny * ETERNITY_PORTAL_PUSH;
					Pos.z = Portal->centroid.z + Side * Portal->Poly[ 0 ].nz * ETERNITY_PORTAL_PUSH;
					if( PointInsideSkin( &Pos, g ) )
					{
						AddCandidate( &Pos, g );
						Placed = true;
					}
				}
			}
			if( Placed ) continue;

			// no usable normal: towards the group centre
			Dir.x = Grp->center.x - Portal->centroid.x;
			Dir.y = Grp->center.y - Portal->centroid.y;
			Dir.z = Grp->center.z - Portal->centroid.z;
			if( VectorLength( &Dir ) < 1.0F ) continue;
			NormaliseVector( &Dir );
			Pos.x = Portal->centroid.x + Dir.x * ETERNITY_PORTAL_PUSH;
			Pos.y = Portal->centroid.y + Dir.y * ETERNITY_PORTAL_PUSH;
			Pos.z = Portal->centroid.z + Dir.z * ETERNITY_PORTAL_PUSH;
			AddCandidate( &Pos, g );
		}
	}

	// a coarse grid inside every group: waypoints around corners of winding areas
	for( g = 0; g < Mloadheader.num_groups; g++ )
	{
		float	Spacing, Volume;
		int		nx, ny, nz, ix, iy, iz;

		Grp = &Mloadheader.Group[ g ];
		Volume = 8.0F * Grp->half_size.x * Grp->half_size.y * Grp->half_size.z;
		Spacing = (float) pow( Volume / ETERNITY_GRID_PER_GROUP, 1.0 / 3.0 );
		if( Spacing < ETERNITY_GRID_MIN_SPACING ) Spacing = ETERNITY_GRID_MIN_SPACING;
		nx = (int) ( 2.0F * Grp->half_size.x / Spacing ) + 1;
		ny = (int) ( 2.0F * Grp->half_size.y / Spacing ) + 1;
		nz = (int) ( 2.0F * Grp->half_size.z / Spacing ) + 1;
		for( ix = 0; ix < nx; ix++ )
		for( iy = 0; iy < ny; iy++ )
		for( iz = 0; iz < nz; iz++ )
		{
			Pos.x = Grp->center.x - Grp->half_size.x + ( 2.0F * Grp->half_size.x ) * ( (float) ix + 0.5F ) / (float) nx;
			Pos.y = Grp->center.y - Grp->half_size.y + ( 2.0F * Grp->half_size.y ) * ( (float) iy + 0.5F ) / (float) ny;
			Pos.z = Grp->center.z - Grp->half_size.z + ( 2.0F * Grp->half_size.z ) * ( (float) iz + 0.5F ) / (float) nz;
			if( PointInsideSkin( &Pos, g ) )
				AddCandidate( &Pos, g );
		}
	}

	DebugPrintf( "Eternity: %d groups ( %d separate by portals ), %d start positions, %d pickup positions -> %d node candidates\n",
		Mloadheader.num_groups, CountGroupPieces(), num_start_positions, NumRegenPoints, NumCand );

	NodeGenerate( CandPos, CandGroup, NumCand, ETERNITY_LINK_RADIUS, ETERNITY_MAX_LINK_DIST );
}

/*===================================================================
	Procedure	:	Level loaded: generate nodes, reset spawner state
===================================================================*/
void EternityStartLevel( void )
{
	int i;

	if( !NodeNetworkHeader.State )
		GenerateNodes();

	for( i = 0; i < MAXGROUPS; i++ ) AreaCooldown[ i ] = 0.0F;
	for( i = 0; i < MAXENEMIES; i++ ) FarTime[ i ] = 0.0F;
	TickTimer = 0.0F;
	StartDelay = ETERNITY_START_DELAY;

	AddColourMessageToQue( SystemMessageColour, "ETERNITY - SURVIVE" );
}

/*===================================================================
	Procedure	:	Kill bookkeeping ( called from KillUsedEnemy )
===================================================================*/
void EternityEnemyKilled( ENEMY * Enemy )
{
	int Wave;

	if( !EternityMode || EternityQuietKill ) return;

	EternityKills++;
	if( Enemy )
		EternityScore += EternityEnemyPoints( Enemy->Type );

	if( EternitySubMode == ETERNITY_MODE_TIMED )
	{
		// rounds: the wave rises with kills
		Wave = 1 + ( EternityKills / ETERNITY_KILLS_PER_WAVE );
		if( Wave > EternityWave )
		{
			EternityWave = Wave;
			AddColourMessageToQue( SystemMessageColour, "ETERNITY WAVE %d", EternityWave );
		}
		return;
	}

	// levels: the biker was defeated
	if( ( LevelPhase == PHASE_BIKER ) && Enemy && ( Enemy == Biker ) )
		NextLevel();
}

int EternityNumEnemies( void )
{
	int n = 0;
	ENEMY * Enemy;

	for( Enemy = FirstEnemyUsed; Enemy; Enemy = Enemy->NextUsed ) n++;
	return n;
}

/*===================================================================
	Spawner helpers
===================================================================*/
static bool GroupIsNear( u_int16_t Group, u_int16_t PlayerGroup )
{
	if( Group == PlayerGroup ) return true;
	if( GroupsAreConnected( PlayerGroup, Group ) ) return true;
	if( GroupsAreVisible( PlayerGroup, Group ) ) return true;
	return false;
}

static u_int16_t ChooseEnemyType( void )
{
	int		i, Total = 0, r, Pass;
	bool	Bikers = ( EternitySubMode != ETERNITY_MODE_TIMED );
	bool	Defaults = false;

	// the player's chances; if all types unlocked so far are set to 0, the default chances
	for( Pass = 0; Pass < 2; Pass++ )
	{
		Defaults = ( Pass == 1 );
		Total = 0;
		for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
		{
			if( ( EternityPool[ i ].MinWave <= EternityWave ) && ( Bikers || !EternityPool[ i ].Biker ) )
				Total += Defaults ? EternityPool[ i ].Weight : EternityGetWeight( i );
		}
		if( Total > 0 ) break;
	}
	if( Total <= 0 ) return EternityPool[ 0 ].Type;

	r = Random_Range( (u_int16_t) Total );
	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
	{
		int w;
		if( EternityPool[ i ].MinWave > EternityWave ) continue;
		if( !Bikers && EternityPool[ i ].Biker ) continue;
		w = Defaults ? EternityPool[ i ].Weight : EternityGetWeight( i );
		if( r < w ) return EternityPool[ i ].Type;
		r -= w;
	}
	return EternityPool[ 0 ].Type;
}

// levels: the end-of-level biker, a tougher one every level
static u_int16_t ChooseBikerType( void )
{
	u_int16_t	Bikers[ ETERNITY_POOL_SIZE ];
	int			i, n = 0;

	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
	{
		if( EternityPool[ i ].Biker ) Bikers[ n++ ] = EternityPool[ i ].Type;
	}
	if( !n ) return EternityPool[ 0 ].Type;
	i = EternityWave - 1;
	if( i >= n ) i = n - 1;
	return Bikers[ i ];
}

static bool TooCloseToEnemy( VECTOR * Pos )
{
	ENEMY * Enemy;

	for( Enemy = FirstEnemyUsed; Enemy; Enemy = Enemy->NextUsed )
	{
		if( DistanceVector2Vector( &Enemy->Object.Pos, Pos ) < ETERNITY_MIN_ENEMY_DIST )
			return true;
	}
	return false;
}

// pick a node in Group that is far enough from the player and out of sight;
// open levels where everything is in sight ( one room, often small ): one of the
// farthest nodes, in sight, scaled to the size of the room
static NODE * ChooseSpawnNode( u_int16_t Group, VECTOR * PlayerPos, u_int16_t PlayerGroup )
{
	NODE *	Node;
	NODE *	Ok[ 64 ];
	NODE *	Open[ 64 ];
	float	OpenDist[ 64 ];
	int		NumOk = 0, NumOpen = 0, i, n;
	float	d, MaxDist = 0.0F;
	bool	OpenLevel = ( Mloadheader.num_groups <= ETERNITY_OPEN_LEVEL_GROUPS );

	for( Node = NodeInGroup[ Group ]; Node && ( NumOk < 64 ); Node = Node->NextNodeInGroup )
	{
		d = DistanceVector2Vector( &Node->Pos, PlayerPos );
		if( OpenLevel && ( d >= ETERNITY_OPEN_SPAWN_DIST ) && ( NumOpen < 64 ) && !TooCloseToEnemy( &Node->Pos ) )
		{
			Open[ NumOpen ] = Node;
			OpenDist[ NumOpen++ ] = d;
			if( d > MaxDist ) MaxDist = d;
		}
		if( d < ETERNITY_MIN_SPAWN_DIST ) continue;
		if( TooCloseToEnemy( &Node->Pos ) ) continue;
		if( AI_ClearLOS( PlayerPos, PlayerGroup, &Node->Pos ) ) continue;
		Ok[ NumOk++ ] = Node;
	}
	if( NumOk ) return Ok[ Random_Range( (u_int16_t) NumOk ) ];
	if( !NumOpen ) return NULL;

	// keep the farthest ones
	for( i = 0, n = 0; i < NumOpen; i++ )
	{
		if( OpenDist[ i ] >= ETERNITY_OPEN_SPAWN_FRAC * MaxDist ) Open[ n++ ] = Open[ i ];
	}
	return Open[ Random_Range( (u_int16_t) n ) ];
}

static ENEMY * SpawnEnemy( NODE * Node, VECTOR * PlayerPos, u_int16_t Type )
{
	VECTOR		Dir, Up = { 0.0F, 1.0F, 0.0F };
	bool		Failed = false;
	ENEMY	*	Enemy;

	Dir.x = PlayerPos->x - Node->Pos.x;
	Dir.y = 0.0F;
	Dir.z = PlayerPos->z - Node->Pos.z;
	if( VectorLength( &Dir ) < 1.0F ) { Dir.x = 0.0F; Dir.z = 1.0F; }
	NormaliseVector( &Dir );

	if( EnemyTypes[ Type ].ModelNumber == -1 ) return NULL;

	// every enemy carries a shield pickup, dropped when it is destroyed
	Enemy = CreateEnemyOfType( Type, ENEMY_GENTYPE_Initialised, &Node->Pos, &Dir, &Up, (u_int16_t) Node->Group,
							   (u_int16_t) -1, 1, PICKUP_Shield, -1, 0.0F, -1, &Failed );
	if( Enemy )
	{
		FarTime[ Enemy->Index ] = 0.0F;
		DebugPrintf( "Eternity: wave %d spawned %s in group %d ( %s ), %d enemies\n", EternityWave,
			EnemyTypes[ Type ].ModelFilename, Node->Group, Mloadheader.Group[ Node->Group ].name, EternityNumEnemies() );
	}
	return Enemy;
}

static void RemoveFarEnemies( u_int16_t PlayerGroup, float Elapsed )
{
	ENEMY * Enemy;
	ENEMY * Next;
	float	Limit = ETERNITY_DESPAWN_TIME;

	// levels: the rest must be destroyed, only enemies stuck far away for long are removed
	if( ( EternitySubMode == ETERNITY_MODE_LEVELS ) && ( LevelPhase != PHASE_FIGHT ) )
		Limit = SecondsScaled( ETERNITY_CLEAR_DESPAWN_SECS );

	for( Enemy = FirstEnemyUsed; Enemy; Enemy = Next )
	{
		Next = Enemy->NextUsed;
		if( GroupIsNear( Enemy->Object.Group, PlayerGroup ) )
		{
			FarTime[ Enemy->Index ] = 0.0F;
			continue;
		}
		FarTime[ Enemy->Index ] += Elapsed;
		if( FarTime[ Enemy->Index ] >= Limit )
		{
			DebugPrintf( "Eternity: removed far %s in group %d\n", EnemyTypes[ Enemy->Type ].ModelFilename, Enemy->Object.Group );
			if( Enemy == Biker ) Biker = NULL;		// spawned again near the player
			EternityQuietKill = true;
			KillUsedEnemy( Enemy );
			EternityQuietKill = false;
		}
	}
}

// levels: bring the biker near the player
static void SpawnBiker( OBJECT * Player, u_int16_t PlayerGroup, u_int16_t * Areas, int NumAreas )
{
	int			j, Start;
	NODE	*	Node;
	u_int16_t	g, Type = ChooseBikerType();

	Start = Random_Range( (u_int16_t) NumAreas );
	for( j = 0; j < NumAreas; j++ )
	{
		g = Areas[ ( Start + j ) % NumAreas ];
		Node = ChooseSpawnNode( g, &Player->Pos, PlayerGroup );
		if( !Node ) continue;
		Biker = SpawnEnemy( Node, &Player->Pos, Type );
		if( Biker )
		{
			// tougher every level
			Biker->Object.Shield *= 1.0F + 0.5F * (float) ( EternityWave - 1 );
			if( !BikerAnnounced )
				AddColourMessageToQue( SystemMessageColour, "A BIKER IS COMING - DEFEAT HIM" );
			BikerAnnounced = true;
			DebugPrintf( "Eternity: level %d biker %s, shield %.0f\n", EternityWave, EnemyTypes[ Type ].ModelFilename, Biker->Object.Shield );
			return;
		}
	}
}

/*===================================================================
	Procedure	:	Eternity spawner, called every frame in STATUS_SinglePlayer
===================================================================*/
void ProcessEternity( void )
{
	OBJECT	*	Player;
	u_int16_t	PlayerGroup;
	GROUPLIST *	Connected;
	u_int16_t	Areas[ MAXGROUPS + 1 ];
	int			NumAreas, i, j, Start;
	int			InArea[ MAXGROUPS ];
	int			Total, MaxAlive, PerArea, Spawned;
	float		Cooldown, Elapsed;
	ENEMY	*	Enemy;
	NODE	*	Node;
	u_int16_t	g;

	if( !EternityMode || !NodeNetworkHeader.State ) return;
#ifdef DEBUG_ON
	if( EternityShowcase ) return;		// enemy pictures: no spawner
#endif

	for( i = 0; i < Mloadheader.num_groups; i++ )
	{
		if( AreaCooldown[ i ] > 0.0F ) AreaCooldown[ i ] -= framelag;
	}

	Player = &Ships[ WhoIAm ].Object;
	UpdateTimers( Player );
	if( Player->Mode != NORMAL_MODE )
	{
		if( WasAlive ) Deaths++;
		WasAlive = false;
		StartDelay = ETERNITY_START_DELAY;		// give the player time after respawning
		return;
	}
	WasAlive = true;
	AddMissingPowerPods( Player );
	if( StartDelay > 0.0F )
	{
		StartDelay -= framelag;
		return;
	}

	TickTimer += framelag;
	if( TickTimer < ETERNITY_TICK ) return;
	Elapsed = TickTimer;
	TickTimer = 0.0F;

	PlayerGroup = Player->Group;
	if( PlayerGroup >= Mloadheader.num_groups ) return;

	RemoveFarEnemies( PlayerGroup, Elapsed );

	MaxAlive = 4 + 2 * EternityWave;
	if( MaxAlive > 32 ) MaxAlive = 32;
	PerArea = 1 + ( EternityWave + 1 ) / 2;
	if( PerArea > 5 ) PerArea = 5;
	if( ( Mloadheader.num_groups <= ETERNITY_OPEN_LEVEL_GROUPS ) && ( PerArea < MaxAlive / 2 ) )
		PerArea = MaxAlive / 2;		// open levels: few areas, so allow more in each
	Cooldown = ( 20.0F - 1.5F * (float) EternityWave ) * 60.0F;
	if( Cooldown < 6.0F * 60.0F ) Cooldown = 6.0F * 60.0F;

	for( i = 0; i < Mloadheader.num_groups; i++ ) InArea[ i ] = 0;
	Total = 0;
	for( Enemy = FirstEnemyUsed; Enemy; Enemy = Enemy->NextUsed )
	{
		Total++;
		if( Enemy->Object.Group < Mloadheader.num_groups ) InArea[ Enemy->Object.Group ]++;
	}

	// approached areas: the player's group and the groups connected to it
	NumAreas = 0;
	Areas[ NumAreas++ ] = PlayerGroup;
	Connected = ConnectedGroups( PlayerGroup );
	for( i = 0; ( i < Connected->groups ) && ( NumAreas < MAXGROUPS ); i++ )
	{
		if( Connected->group[ i ] != PlayerGroup ) Areas[ NumAreas++ ] = Connected->group[ i ];
	}

	if( EternitySubMode == ETERNITY_MODE_LEVELS )
	{
		if( ( LevelPhase == PHASE_CLEAR ) && !Total )
		{
			LevelPhase = PHASE_BIKER;
			Biker = NULL;
			BikerAnnounced = false;
			DebugPrintf( "Eternity: level %d cleared, biker next\n", EternityWave );
		}
		if( LevelPhase == PHASE_BIKER )
		{
			if( !Biker ) SpawnBiker( Player, PlayerGroup, Areas, NumAreas );
			return;
		}
		if( LevelPhase != PHASE_FIGHT ) return;		// no new enemies once the time is up
	}

	Spawned = 0;
	Start = Random_Range( (u_int16_t) NumAreas );
	for( j = 0; j < NumAreas; j++ )
	{
		if( ( Total >= MaxAlive ) || ( Spawned >= ETERNITY_MAX_SPAWN_PER_TICK ) ) break;
		g = Areas[ ( Start + j ) % NumAreas ];
		if( AreaCooldown[ g ] > 0.0F ) continue;
		if( InArea[ g ] >= PerArea ) continue;

		Node = ChooseSpawnNode( g, &Player->Pos, PlayerGroup );
		if( !Node ) continue;

		if( SpawnEnemy( Node, &Player->Pos, ChooseEnemyType() ) )
		{
			Total++;
			Spawned++;
			InArea[ g ]++;
			if( InArea[ g ] >= PerArea )
				AreaCooldown[ g ] = Cooldown;
		}
	}
}

/*===================================================================
	Procedure	:	Respawn position: a start position away from enemies
	Output		:	int16_t start position index
===================================================================*/
int16_t EternityRespawnPos( void )
{
	int16_t		i, Best = 0;
	float		BestDist = -1.0F, d, Nearest;
	ENEMY	*	Enemy;

	if( !num_start_positions ) return 0;

	for( i = 0; i < num_start_positions; i++ )
	{
		Nearest = 1.0e9F;
		for( Enemy = FirstEnemyUsed; Enemy; Enemy = Enemy->NextUsed )
		{
			d = DistanceVector2Vector( &Enemy->Object.Pos, &StartPositions[ i ].Pos );
			if( d < Nearest ) Nearest = d;
		}
		// some randomness so the player does not always restart at the same place
		Nearest *= 0.75F + 0.5F * ( (float) Random_Range( 1000 ) / 1000.0F );
		if( Nearest > BestDist )
		{
			BestDist = Nearest;
			Best = i;
		}
	}
	return Best;
}
