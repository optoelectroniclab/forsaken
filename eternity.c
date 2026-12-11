/*===================================================================
	eternity.c : Eternity game mode

	- a single-player game ( STATUS_SinglePlayer ) on a multiplayer level
	  chosen in the menu ( default ETERNITY_LEVEL );
	- sub-modes: 10 minute rounds with a highscore table after each round,
	  or survival until all lives are lost with the level rising every
	  5 minutes; enemies give points by their strength;
	- multiplayer levels have no .NOD, so the AI node network is generated
	  from start positions, pickup positions, portals and group centres;
	- an area is a level group: when the player is in group G, G and the
	  groups connected to G are "approached" and get enemies, placed out
	  of the player's sight;
	- enemies in far away areas are removed quietly ( no kill count, no
	  pickups ), so the enemy slots never run out;
	- the wave ( 1 + kills / ETERNITY_KILLS_PER_WAVE, survival: 1 + minutes / 5 )
	  raises the number of enemies and unlocks tougher types.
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
bool InitLevels( char * levels_list );

/*===================================================================
		Defines
===================================================================*/
#define	ETERNITY_TICK				( 30.0F )			// spawner runs every 0.5 s ( 60 Hz units )
#define	ETERNITY_START_DELAY		( 3.0F * 60.0F )	// grace time after ( re )spawning
#define	ETERNITY_DESPAWN_TIME		( 15.0F * 60.0F )	// time in a far away area before removal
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

static	float	TickTimer;
static	float	StartDelay;
static	float	AreaCooldown[ MAXGROUPS ];
static	float	FarTime[ MAXENEMIES ];
static	int		LastLifeKills;

static	float	GameTime;			// 60 Hz units since the start of the game ( survival ) or round ( timed )
static	int		RoundNum;			// timed: current round, 1..
static	bool	GameOverDone;		// game over: score recorded

// highscore overlay
static	float	OverlayTime;		// > 0: table is shown ( 60 Hz units )
static	bool	OverlayGameOver;	// shown until the game is left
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
	int			Weight;
} ETERNITY_POOL;

// flying and crawling AI only: turrets need wall mounts, bosses and leaders are left out
static const ETERNITY_POOL EternityPool[] = {
	{ ENEMY_Hunter,			1, 4 },
	{ ENEMY_SnubBot,		1, 4 },
	{ ENEMY_AirMoble,		1, 3 },
	{ ENEMY_LazerBot,		1, 3 },
	{ ENEMY_Swarm,			2, 3 },
	{ ENEMY_Shade,			2, 2 },
	{ ENEMY_Supressor,		3, 3 },
	{ ENEMY_Legz,			3, 2 },
	{ ENEMY_MineLayer,		4, 1 },
	{ ENEMY_Mekton,			4, 2 },
	{ ENEMY_Bike_Beard,		4, 1 },
	{ ENEMY_Bike_LAJay,		4, 1 },
	{ ENEMY_Bike_ExCop,		5, 1 },
	{ ENEMY_Bike_Foetoid,	5, 1 },
	{ ENEMY_GuardBot,		6, 1 },
	{ ENEMY_Bike_HK5,		6, 1 },
	{ ENEMY_Bike_Cerbero,	7, 1 },
};
#define	ETERNITY_POOL_SIZE	( (int) ( sizeof( EternityPool ) / sizeof( EternityPool[ 0 ] ) ) )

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
	Lives = ETERNITY_START_LIVES;
	EternityMode = true;
	EternityKills = 0;
	EternityWave = 1;
	EternityScore = 0;
	LastLifeKills = 0;
	GameTime = 0.0F;
	RoundNum = 1;
	GameOverDone = false;
	OverlayTime = 0.0F;
	OverlayGameOver = false;
	return true;
}

const char * EternityModeName( int Mode )
{
	return ( Mode == ETERNITY_MODE_SURVIVAL ) ? "survival" : "10 minute rounds";
}

const char * EternityLevelDescription( void )
{
	if( EternitySubMode == ETERNITY_MODE_SURVIVAL )
		return "Survive as long as you can. Every 5 minutes the level rises and tougher enemies appear. "
			   "The game is over when all lives are lost.";
	return "Score as many points as you can in 10 minutes. After each round the highscores are shown, "
		   "your health is restored and the next round starts at once.";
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
	Highscores: one table per sub-mode in ETERNITY_SCORES_FILE,
	one line per entry: <mode> <score> <wave> <level> <name>
===================================================================*/
int EternityLoadHiScores( int Mode, ETERNITY_HISCORE * Table )
{
	FILE *	f;
	char	Line[ 256 ];
	int		n = 0, m, i;
	ETERNITY_HISCORE	e;

	f = file_open( ETERNITY_SCORES_FILE, "r" );
	if( !f ) return 0;
	while( fgets( Line, sizeof( Line ), f ) )
	{
		char * p;
		int Used = 0;

		memset( &e, 0, sizeof( e ) );
		if( sscanf( Line, "%d %d %d %31s %n", &m, &e.Score, &e.Wave, e.Level, &Used ) < 4 ) continue;
		if( ( m != Mode ) || ( Used <= 0 ) ) continue;
		strncpy( e.Name, Line + Used, sizeof( e.Name ) - 1 );
		for( p = e.Name; *p; p++ )
		{
			if( ( *p == '\r' ) || ( *p == '\n' ) ) { *p = 0; break; }
		}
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

// insert Score into the table of the current sub-mode, returns the row or -1
static int RecordScore( int Score )
{
	ETERNITY_HISCORE	Tables[ ETERNITY_NUM_MODES + 1 ][ ETERNITY_MAX_HISCORES ];
	int		Counts[ ETERNITY_NUM_MODES + 1 ];
	int		m, i, Rank = -1;
	FILE *	f;
	ETERNITY_HISCORE	e;

	for( m = 1; m <= ETERNITY_NUM_MODES; m++ )
		Counts[ m ] = EternityLoadHiScores( m, Tables[ m ] );

	m = EternitySubMode;
	if( Score > 0 )
	{
		memset( &e, 0, sizeof( e ) );
		e.Score = Score;
		e.Wave = EternityWave;
		if( ( LevelNum >= 0 ) && ( LevelNum < NumLevels ) )
			strncpy( e.Level, ShortLevelNames[ LevelNum ], sizeof( e.Level ) - 1 );
		else
			strcpy( e.Level, "?" );
		strncpy( e.Name, biker_name[ 0 ] ? biker_name : "player", sizeof( e.Name ) - 1 );

		for( i = 0; i < Counts[ m ]; i++ )
		{
			if( Score > Tables[ m ][ i ].Score ) break;
		}
		if( i < ETERNITY_MAX_HISCORES )
		{
			int j;
			int n = Counts[ m ] < ETERNITY_MAX_HISCORES ? Counts[ m ] + 1 : ETERNITY_MAX_HISCORES;
			for( j = n - 1; j > i; j-- ) Tables[ m ][ j ] = Tables[ m ][ j - 1 ];
			Tables[ m ][ i ] = e;
			Counts[ m ] = n;
			Rank = i;

			f = file_open( ETERNITY_SCORES_FILE, "w" );
			if( f )
			{
				int k;
				for( k = 1; k <= ETERNITY_NUM_MODES; k++ )
				{
					for( j = 0; j < Counts[ k ]; j++ )
						fprintf( f, "%d %d %d %s %s\n", k, Tables[ k ][ j ].Score, Tables[ k ][ j ].Wave,
								 Tables[ k ][ j ].Level, Tables[ k ][ j ].Name );
				}
				fclose( f );
			}
			else
				DebugPrintf( "Eternity: unable to write %s\n", ETERNITY_SCORES_FILE );
		}
	}

	// the overlay shows the table of this sub-mode
	OverlayMode = m;
	OverlayCount = Counts[ m ];
	memcpy( OverlayTable, Tables[ m ], sizeof( OverlayTable ) );
	OverlayRank = Rank;
	OverlayScore = Score;
	OverlayRound = RoundNum;

	DebugPrintf( "Eternity: %s score %d ( round %d, wave %d ) -> %s\n", EternityModeName( m ), Score, RoundNum,
		EternityWave, ( Rank >= 0 ) ? "highscore" : "no highscore" );
	if( Rank >= 0 )
	{
		DebugPrintf( "Eternity: new highscore, rank %d of %d\n", Rank + 1, Counts[ m ] );
		PlaySfx( SFX_BIKER_VP, 1.0F );	// acknowledging speech of the player's biker
	}
	return Rank;
}

/*===================================================================
	Timers: round end ( timed ) and level rise ( survival )
===================================================================*/
static float SecondsScaled( int Seconds )
{
	int Scale = ( EternityCmdTimeScale > 0 ) ? EternityCmdTimeScale : 1;
	return (float) Seconds * 60.0F / (float) Scale;
}

static void EndRound( OBJECT * Player )
{
	GLOBALSHIP * Ship = &Ships[ WhoIAm ];

	RecordScore( EternityScore );
	OverlayGameOver = false;
	OverlayTime = ETERNITY_OVERLAY_TIME;
	AddColourMessageToQue( SystemMessageColour, "ROUND %d OVER - SCORE %d", RoundNum, EternityScore );

	// next round at once: health restored, inventory kept
	RoundNum++;
	EternityScore = 0;
	GameTime = 0.0F;
	if( Player->Mode == NORMAL_MODE )
	{
		if( Ship->Object.Shield < Start_Shield ) Ship->Object.Shield = Start_Shield;
		if( Ship->Object.Hull < Start_Hull ) Ship->Object.Hull = Start_Hull;
	}
	DebugPrintf( "Eternity: round %d started, shield %.0f hull %.0f\n", RoundNum, Ship->Object.Shield, Ship->Object.Hull );
}

static void UpdateTimers( OBJECT * Player )
{
	int Wave;

	if( Player->Mode == GAMEOVER_MODE )
	{
		if( !GameOverDone )
		{
			GameOverDone = true;
			RecordScore( EternityScore );
			OverlayGameOver = true;
			OverlayTime = ETERNITY_OVERLAY_TIME;
		}
		return;
	}

	if( OverlayTime > 0.0F ) OverlayTime -= framelag;

	GameTime += framelag;
	if( EternitySubMode == ETERNITY_MODE_TIMED )
	{
		if( GameTime >= SecondsScaled( ETERNITY_ROUND_SECONDS ) )
			EndRound( Player );
	}
	else
	{
		Wave = 1 + (int) ( GameTime / SecondsScaled( ETERNITY_LEVEL_SECONDS ) );
		if( Wave > EternityWave )
		{
			EternityWave = Wave;
			AddColourMessageToQue( SystemMessageColour, "ETERNITY LEVEL %d", EternityWave );
			DebugPrintf( "Eternity: survival level %d\n", EternityWave );
		}
	}
}

/*===================================================================
	HUD lines below the lives
===================================================================*/
void EternityDrawHUD( void )
{
	char	Buf[ 64 ];
	int		Secs;

	if( !EternityMode ) return;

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
	else
	{
		Secs = (int) ( GameTime / 60.0F );
		Print4x5Text( "TIME", 8, FontHeight * 3, 2 );
		snprintf( Buf, sizeof( Buf ), "%d:%02d  LEVEL %d", Secs / 60, Secs % 60, EternityWave );
	}
	Print4x5Text( Buf, 8 + ( 8 * FontWidth ), FontHeight * 3, 1 );
}

/*===================================================================
	Highscore table overlay ( in-game menu font and colour )
===================================================================*/
void EternityDrawOverlay( void )
{
	char	Buf[ 96 ];
	int		y, i, Col, Line;

	if( !EternityMode ) return;
	if( !OverlayGameOver && ( OverlayTime <= 0.0F ) ) return;
	if( OverlayGameOver && ( Ships[ WhoIAm ].Object.Mode != GAMEOVER_MODE ) ) return;

	Line = FontHeight + 2;
	if( OverlayGameOver )
		y = ( render_info.window_size.cy >> 1 );					// below "Game Over"
	else
		y = ( render_info.window_size.cy >> 1 ) - ( Line * 8 );

	if( OverlayGameOver )
		snprintf( Buf, sizeof( Buf ), "ETERNITY %s - FINAL SCORE %d", EternityModeName( OverlayMode ), OverlayScore );
	else
		snprintf( Buf, sizeof( Buf ), "ETERNITY - ROUND %d OVER - SCORE %d", OverlayRound, OverlayScore );
	CenterPrint4x5Text( Buf, y, InGameMenuColour );
	y += Line;

	if( OverlayRank >= 0 )
	{
		snprintf( Buf, sizeof( Buf ), "NEW HIGHSCORE - RANK %d", OverlayRank + 1 );
		CenterPrint4x5Text( Buf, y, 1 );
	}
	y += Line * 2;

	snprintf( Buf, sizeof( Buf ), "%-3s %-16s %7s %5s  %-10s", "", "NAME", "SCORE", "LEVEL", "MAP" );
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
		snprintf( Buf, sizeof( Buf ), "%-3s %-16.16s %7d %5d  %-10.10s", Num, OverlayTable[ i ].Name,
				  OverlayTable[ i ].Score, OverlayTable[ i ].Wave, OverlayTable[ i ].Level );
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
		DebugPrintf( "Eternity: %s from wave %d, shield %d, %d points\n", EnemyTypes[ EternityPool[ i ].Type ].ModelFilename,
			EternityPool[ i ].MinWave, EnemyTypes[ EternityPool[ i ].Type ].Shield, EternityEnemyPoints( EternityPool[ i ].Type ) );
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
	if( Ships[ WhoIAm ].Object.Mode == GAMEOVER_MODE ) return;

	EternityKills++;
	if( Enemy )
		EternityScore += EternityEnemyPoints( Enemy->Type );

	// survival: the level rises with time ( UpdateTimers ), timed: with kills
	Wave = 1 + ( EternityKills / ETERNITY_KILLS_PER_WAVE );
	if( ( EternitySubMode == ETERNITY_MODE_TIMED ) && ( Wave > EternityWave ) )
	{
		EternityWave = Wave;
		AddColourMessageToQue( SystemMessageColour, "ETERNITY WAVE %d", EternityWave );
	}
	if( ( EternityKills - LastLifeKills ) >= ETERNITY_KILLS_PER_LIFE )
	{
		LastLifeKills = EternityKills;
		if( Lives < ETERNITY_MAX_LIVES )
		{
			Lives++;
			AddColourMessageToQue( SystemMessageColour, "EXTRA LIFE" );
		}
	}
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
	int i, Total = 0, r;

	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
		if( EternityPool[ i ].MinWave <= EternityWave ) Total += EternityPool[ i ].Weight;

	r = Random_Range( (u_int16_t) Total );
	for( i = 0; i < ETERNITY_POOL_SIZE; i++ )
	{
		if( EternityPool[ i ].MinWave > EternityWave ) continue;
		if( r < EternityPool[ i ].Weight ) return EternityPool[ i ].Type;
		r -= EternityPool[ i ].Weight;
	}
	return EternityPool[ 0 ].Type;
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

static ENEMY * SpawnEnemy( NODE * Node, VECTOR * PlayerPos )
{
	VECTOR		Dir, Up = { 0.0F, 1.0F, 0.0F };
	u_int16_t	Type;
	bool		Failed = false;
	ENEMY	*	Enemy;

	Dir.x = PlayerPos->x - Node->Pos.x;
	Dir.y = 0.0F;
	Dir.z = PlayerPos->z - Node->Pos.z;
	if( VectorLength( &Dir ) < 1.0F ) { Dir.x = 0.0F; Dir.z = 1.0F; }
	NormaliseVector( &Dir );

	Type = ChooseEnemyType();
	if( EnemyTypes[ Type ].ModelNumber == -1 ) return NULL;

	Enemy = CreateEnemyOfType( Type, ENEMY_GENTYPE_Initialised, &Node->Pos, &Dir, &Up, (u_int16_t) Node->Group,
							   (u_int16_t) -1, 1, -1, -1, 0.0F, -1, &Failed );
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

	for( Enemy = FirstEnemyUsed; Enemy; Enemy = Next )
	{
		Next = Enemy->NextUsed;
		if( GroupIsNear( Enemy->Object.Group, PlayerGroup ) )
		{
			FarTime[ Enemy->Index ] = 0.0F;
			continue;
		}
		FarTime[ Enemy->Index ] += Elapsed;
		if( FarTime[ Enemy->Index ] >= ETERNITY_DESPAWN_TIME )
		{
			DebugPrintf( "Eternity: removed far %s in group %d\n", EnemyTypes[ Enemy->Type ].ModelFilename, Enemy->Object.Group );
			EternityQuietKill = true;
			KillUsedEnemy( Enemy );
			EternityQuietKill = false;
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

	for( i = 0; i < Mloadheader.num_groups; i++ )
	{
		if( AreaCooldown[ i ] > 0.0F ) AreaCooldown[ i ] -= framelag;
	}

	Player = &Ships[ WhoIAm ].Object;
	UpdateTimers( Player );
	if( Player->Mode != NORMAL_MODE )
	{
		StartDelay = ETERNITY_START_DELAY;		// give the player time after respawning
		return;
	}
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

		if( SpawnEnemy( Node, &Player->Pos ) )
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
