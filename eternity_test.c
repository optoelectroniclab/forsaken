/*===================================================================
	eternity_test.c : unattended test drive of the Eternity mode
	( debug builds only, command line option -EternityTour )

	- turns god mode on so the test never stops at a death;
	- every TOUR_STEP seconds moves the player to a node in another area,
	  preferring areas not visited yet, so the spawner sees the player
	  approach new areas;
	- every TOUR_SHOT seconds destroys the nearest enemy the player can
	  see, through the normal damage path, so kills, waves and pickup
	  drops are exercised;
	- writes its progress to the debug log ( prefix "EternityTour:" );
	- -EternityTourDie <s>: no god mode, the player is destroyed every s
	  seconds ( game over tests; respawn keys come from -TestKeys ).
===================================================================*/
#ifdef DEBUG_ON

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
#include "enemies.h"
#include "primary.h"
#include "ai.h"
#include "util.h"
#include "pickups.h"
#include "eternity.h"

#define	TOUR_STEP	( 8.0F * 60.0F )
#define	TOUR_SHOT	( 2.0F * 60.0F )

extern	MLOADHEADER		Mloadheader;
extern	float			framelag;
extern	bool			GodMode;
extern	ENEMY		*	FirstEnemyUsed;
extern	ENEMY_TYPES		EnemyTypes[ MAX_ENEMY_TYPES ];
extern	NODENETWORKHEADER	NodeNetworkHeader;
extern	NODE		*	NodeInGroup[ MAXGROUPS ];
extern	int16_t			Lives;
extern	int16_t			NumPickupType[ MAXPICKUPTYPES ];
extern	bool			Panel;
extern	VECTOR			Forward;
extern	VECTOR			SlideUp;

bool	EternityTour = false;
int		EternityTourDieSecs = 0;
static	float	DieTimer = 0.0F;

static	float	StepTimer = 0.0F;
static	float	ShotTimer = 0.0F;
static	int		Steps = 0;
static	bool	Visited[ MAXGROUPS ];
static	int		NumVisited = 0;

static NODE * TourNextNode( u_int16_t CurrentGroup )
{
	NODE *	Node;
	int		i, n, Tries;

	// prefer a node in an area that has not been visited yet
	for( Tries = 0; Tries < 2; Tries++ )
	{
		n = Random_Range( (u_int16_t) NodeNetworkHeader.NumOfNodes );
		for( i = 0; i < NodeNetworkHeader.NumOfNodes; i++ )
		{
			Node = NodeNetworkHeader.FirstNode + ( ( n + i ) % NodeNetworkHeader.NumOfNodes );
			if( Node->Group == CurrentGroup ) continue;
			if( ( Tries == 0 ) && Visited[ Node->Group ] ) continue;
			return Node;
		}
	}
	return NULL;
}

static void TourShoot( OBJECT * Player )
{
	ENEMY *	Enemy;
	ENEMY *	Best = NULL;
	float	d, BestDist = 0.0F;
	VECTOR	Dir;

	for( Enemy = FirstEnemyUsed; Enemy; Enemy = Enemy->NextUsed )
	{
		if( !( Enemy->Status & ENEMY_STATUS_Enable ) ) continue;
		if( !AI_ClearLOS( &Player->Pos, Player->Group, &Enemy->Object.Pos ) ) continue;
		d = DistanceVector2Vector( &Player->Pos, &Enemy->Object.Pos );
		if( !Best || ( d < BestDist ) ) { Best = Enemy; BestDist = d; }
	}
	if( !Best ) return;

	Dir.x = Best->Object.Pos.x - Player->Pos.x;
	Dir.y = Best->Object.Pos.y - Player->Pos.y;
	Dir.z = Best->Object.Pos.z - Player->Pos.z;
	NormaliseVector( &Dir );

	DebugPrintf( "EternityTour: shooting %s at distance %.0f\n", EnemyTypes[ Best->Type ].ModelFilename, BestDist );
	if( DamageEnemy( Best, -100000.0F, &Best->Object.Pos, &Dir, 0.0F, WhoIAm, OWNER_SHIP ) )
	{
		CreateNewExplosion( &Best->Object.Pos, &Dir, Best->Object.Group );
		KillUsedEnemy( Best );
	}
}

void ProcessEternityTour( void )
{
	OBJECT *	Player = &Ships[ WhoIAm ].Object;
	NODE *		Node;

	if( !NodeNetworkHeader.State ) return;
	GodMode = ( EternityTourDieSecs <= 0 );

	if( Player->Mode != NORMAL_MODE ) return;

	if( EternityTourDieSecs > 0 )
	{
		DieTimer += framelag;
		if( DieTimer >= (float) EternityTourDieSecs * 60.0F )
		{
			DieTimer = 0.0F;
			DebugPrintf( "EternityTour: destroying the player, score %d\n", EternityScore );
			Ships[ WhoIAm ].Damage = 1024.0F;
			Ships[ WhoIAm ].ShipThatLastHitMe = MAX_PLAYERS;
			if( DoDamage( OVERRIDE_INVUL ) == 1 )
			{
				// as for a death by an enemy ( models.c )
				Ships[ WhoIAm ].ShipThatLastKilledMe = MAX_PLAYERS;
				Player->Mode = DEATH_MODE;
				Ships[ WhoIAm ].Timer = 0.0F;
			}
			return;
		}
	}

	if( !Visited[ Player->Group ] )
	{
		Visited[ Player->Group ] = true;
		NumVisited++;
	}

	ShotTimer += framelag;
	if( ShotTimer >= TOUR_SHOT )
	{
		ShotTimer = 0.0F;
		TourShoot( Player );
	}

	StepTimer += framelag;
	if( StepTimer < TOUR_STEP ) return;
	StepTimer = 0.0F;

	DebugPrintf( "EternityTour: step %d in group %d ( %s ): enemies %d, kills %d, wave %d, areas visited %d of %d, power pods %d, power level %d\n",
		Steps, Player->Group, Mloadheader.Group[ Player->Group ].name, EternityNumEnemies(),
		EternityKills, EternityWave, NumVisited, Mloadheader.num_groups, NumPickupType[ PICKUP_PowerPod ], Player->PowerLevel );

	Node = TourNextNode( Player->Group );
	if( !Node ) return;

	Player->Pos = Node->Pos;
	Player->Group = (u_int16_t) Node->Group;
	Player->Speed.x = Player->Speed.y = Player->Speed.z = 0.0F;
	Player->NearestNode = NULL;
	Player->LastNearestNode = NULL;
	Steps++;
	DebugPrintf( "EternityTour: moved to node %d in group %d ( %s )\n", Node->NodeNum, Node->Group, Mloadheader.Group[ Node->Group ].name );
}

/*===================================================================
	Enemy pictures ( -EternityShowcase ): the camera stays at the start
	position with the HUD off, every pool type is shown for SHOW_STEP in
	front of it, frozen and turned towards the camera, one after another.
	A window capture in the middle of each step gives the picture of the
	enemies page ( log prefix EternityShowcase: ).
===================================================================*/
#include "bsp.h"
bool	EternityShowcase = false;

#define	SHOW_SETTLE		( 6.0F * 60.0F )
#define	SHOW_STEP		( 4.0F * 60.0F )
#define	SHOW_DIST		( 4.0F )			// distance in enemy radii
#define	SHOW_MIN_DIST	( 1.0F * SHIP_RADIUS )
#define	SHOW_BIKER_DIST	( 0.4F )
#define	SHOW_YAW		( 35.0F )

static	bool	ShowInit = false;
static	int		ShowIndex = -1;
static	float	ShowTimer = 0.0F;
static	ENEMY *	ShowEnemy = NULL;
static	VECTOR	ShowCamPos, ShowFwd, ShowUp, ShowPos;
static	QUAT	ShowCamQuat, ShowQuat;
static	u_int16_t	ShowGroup, ShowEnemyGroup;

static void ShowNext( void )
{
	u_int16_t	Type;
	VECTOR		Right, Dir;
	float		Dist, a;
	bool		Failed = false;

	if( ShowEnemy )
	{
		EternityQuietKill = true;
		KillUsedEnemy( ShowEnemy );
		EternityQuietKill = false;
		ShowEnemy = NULL;
	}
	ShowIndex++;
	if( ShowIndex >= ETERNITY_POOL_TYPES )
	{
		if( ShowIndex == ETERNITY_POOL_TYPES ) DebugPrintf( "EternityShowcase: done\n" );
		ShowIndex = ETERNITY_POOL_TYPES + 1;
		return;
	}

	Type = EternityPoolType( ShowIndex );
	Dist = EnemyTypes[ Type ].Radius * SHOW_DIST;
	if( !strncasecmp( EnemyTypes[ Type ].ModelFilename + strlen( EnemyTypes[ Type ].ModelFilename ) - 4, ".mxa", 4 ) )
		Dist *= SHOW_BIKER_DIST;		// biker models are much smaller than their radius
	if( Dist < SHOW_MIN_DIST ) Dist = SHOW_MIN_DIST;
	ShowPos.x = ShowCamPos.x + ShowFwd.x * Dist;
	ShowPos.y = ShowCamPos.y + ShowFwd.y * Dist;
	ShowPos.z = ShowCamPos.z + ShowFwd.z * Dist;
	ShowEnemyGroup = ShowGroup;
	if( !PointInsideSkin( &ShowPos, ShowGroup ) )
	{
		u_int16_t g;
		for( g = 0; g < Mloadheader.num_groups; g++ )
		{
			if( PointInsideSkin( &ShowPos, g ) ) { ShowEnemyGroup = g; break; }
		}
	}

	// facing the camera, turned by SHOW_YAW
	CrossProduct( &ShowUp, &ShowFwd, &Right );
	NormaliseVector( &Right );
	a = SHOW_YAW * ( 3.14159265F / 180.0F );
	Dir.x = -ShowFwd.x * (float) cos( a ) + Right.x * (float) sin( a );
	Dir.y = -ShowFwd.y * (float) cos( a ) + Right.y * (float) sin( a );
	Dir.z = -ShowFwd.z * (float) cos( a ) + Right.z * (float) sin( a );
	NormaliseVector( &Dir );
	QuatFromDirAndUp( &Dir, &ShowUp, &ShowQuat );

	ShowEnemy = CreateEnemyOfType( Type, ENEMY_GENTYPE_Initialised, &ShowPos, &Dir, &ShowUp, ShowEnemyGroup,
								   (u_int16_t) -1, 1, -1, -1, 0.0F, -1, &Failed );
	DebugPrintf( "EternityShowcase: %d %s ( %s ) radius %.0f dist %.0f group %d %s\n", ShowIndex, EternityPoolName( ShowIndex ),
		EnemyTypes[ Type ].ModelFilename, EnemyTypes[ Type ].Radius, Dist, ShowEnemyGroup, ShowEnemy ? "shown" : "FAILED" );
}

void ProcessEternityShowcase( void )
{
	OBJECT * Player = &Ships[ WhoIAm ].Object;

	GodMode = true;
	Panel = false;
	if( Player->Mode != NORMAL_MODE ) return;

	if( !ShowInit )
	{
		ShowInit = true;
		ShowCamPos = Player->Pos;
		ShowGroup = Player->Group;
		ShowCamQuat = Player->Quat;
		ApplyMatrix( &Player->FinalMat, &Forward, &ShowFwd );
		ApplyMatrix( &Player->FinalMat, &SlideUp, &ShowUp );
		NormaliseVector( &ShowFwd );
		NormaliseVector( &ShowUp );
		ShowTimer = 0.0F;
		DebugPrintf( "EternityShowcase: camera in group %d\n", ShowGroup );
	}

	// camera frozen
	Player->Pos = ShowCamPos;
	Player->Group = ShowGroup;
	Player->Quat = ShowCamQuat;
	Player->Speed.x = Player->Speed.y = Player->Speed.z = 0.0F;
	MakeQuat( 0.0F, 0.0F, 0.0F, &Player->RotationForce );

	ShowTimer += framelag;
	if( ShowTimer >= ( ( ShowIndex < 0 ) ? SHOW_SETTLE : SHOW_STEP ) )
	{
		ShowTimer = 0.0F;
		ShowNext();
	}

	// enemy frozen and idle
	if( ShowEnemy )
	{
		ShowEnemy->Object.Pos = ShowPos;
		ShowEnemy->Object.Group = ShowEnemyGroup;
		ShowEnemy->Object.Quat = ShowQuat;
		QuatToMatrix( &ShowEnemy->Object.Quat, &ShowEnemy->Object.Mat );
		MatrixTranspose( &ShowEnemy->Object.Mat, &ShowEnemy->Object.InvMat );
		ShowEnemy->Object.Speed.x = ShowEnemy->Object.Speed.y = ShowEnemy->Object.Speed.z = 0.0F;
		MakeQuat( 0.0F, 0.0F, 0.0F, &ShowEnemy->Object.RotationForce );
		ShowEnemy->Object.AI_Mode = AIMODE_IDLE;
	}
}

#endif	// DEBUG_ON
