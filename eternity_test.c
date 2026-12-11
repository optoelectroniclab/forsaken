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
			DebugPrintf( "EternityTour: destroying the player, lives %d, score %d\n", Lives, EternityScore );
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

	DebugPrintf( "EternityTour: step %d in group %d ( %s ): enemies %d, kills %d, wave %d, areas visited %d of %d\n",
		Steps, Player->Group, Mloadheader.Group[ Player->Group ].name, EternityNumEnemies(),
		EternityKills, EternityWave, NumVisited, Mloadheader.num_groups );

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

#endif	// DEBUG_ON
