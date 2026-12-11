/*===================================================================
	testkeys.c : scripted key presses for unattended GUI tests
	( see testkeys.h )
===================================================================*/
#ifdef DEBUG_ON

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <SDL.h>
#include "testkeys.h"

#define TESTKEYS_MAX 256

typedef struct { unsigned int delay; int key; } testkey_step;

static testkey_step steps[ TESTKEYS_MAX ];
static int num_steps = 0;
static int next_step = 0;
static unsigned int last_time = 0;

static int key_from_name( const char * name )
{
	static const struct { const char * name; int key; } names[] = {
		{ "up", SDLK_UP }, { "down", SDLK_DOWN }, { "left", SDLK_LEFT }, { "right", SDLK_RIGHT },
		{ "return", SDLK_RETURN }, { "enter", SDLK_RETURN }, { "escape", SDLK_ESCAPE }, { "esc", SDLK_ESCAPE },
		{ "space", SDLK_SPACE }, { "tab", SDLK_TAB }, { "backspace", SDLK_BACKSPACE },
	};
	size_t i;

	for( i = 0; i < sizeof( names ) / sizeof( names[ 0 ] ); i++ )
		if( !strcmp( name, names[ i ].name ) ) return names[ i ].key;
	if( name[ 0 ] && !name[ 1 ] && isalnum( (unsigned char) name[ 0 ] ) )
		return tolower( (unsigned char) name[ 0 ] );
	if( isdigit( (unsigned char) name[ 0 ] ) )
		return atoi( name );
	return -1;
}

bool testkeys_init( const char * script )
{
	char buf[ 1024 ];
	char * tok;
	char * colon;
	char * star;
	int key, repeat;

	num_steps = next_step = 0;
	if( !script ) return false;
	strncpy( buf, script, sizeof( buf ) - 1 );
	buf[ sizeof( buf ) - 1 ] = 0;

	for( tok = strtok( buf, "," ); tok && num_steps < TESTKEYS_MAX; tok = strtok( NULL, "," ) )
	{
		colon = strchr( tok, ':' );
		if( !colon ) { fprintf( stderr, "testkeys: bad step '%s'\n", tok ); return false; }
		*colon = 0;
		// "<ms>:<key>*<n>" repeats the step n times
		repeat = 1;
		star = strchr( colon + 1, '*' );
		if( star ) { *star = 0; repeat = atoi( star + 1 ); }
		key = key_from_name( colon + 1 );
		if( key < 0 ) { fprintf( stderr, "testkeys: unknown key '%s'\n", colon + 1 ); return false; }
		for( ; repeat > 0 && num_steps < TESTKEYS_MAX; repeat-- )
		{
			steps[ num_steps ].delay = (unsigned int) atoi( tok );
			steps[ num_steps ].key = key;
			num_steps++;
		}
	}
	last_time = SDL_GetTicks();
	return true;
}

static void push_key( int key, bool down )
{
	SDL_Event ev;

	memset( &ev, 0, sizeof( ev ) );
	ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	ev.key.type = ev.type;
	ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	ev.key.keysym.sym = key;
#if !SDL_VERSION_ATLEAST(2,0,0)
	if( key < 128 && isprint( key ) ) ev.key.keysym.unicode = (Uint16) key;
	else if( key == SDLK_RETURN ) ev.key.keysym.unicode = '\r';
#endif
	SDL_PushEvent( &ev );
}

// the key goes up a few frames after it went down, so polled key states
// ( KEY_RELEASED ) see the press as well as the menus' key events
#define TESTKEYS_HOLD_MS 60
static int held_key = -1;
static unsigned int held_since;

void testkeys_process( void )
{
	unsigned int now;

	now = SDL_GetTicks();
	if( held_key >= 0 )
	{
		if( now - held_since < TESTKEYS_HOLD_MS ) return;
		push_key( held_key, false );
		held_key = -1;
	}
	if( next_step >= num_steps ) return;
	if( now - last_time < steps[ next_step ].delay ) return;

	push_key( steps[ next_step ].key, true );
	held_key = steps[ next_step ].key;
	held_since = now;
	printf( "testkeys: step %d key %d at %u ms\n", next_step, steps[ next_step ].key, now );
	fflush( stdout );
	last_time = now;
	next_step++;
}

int testkeys_held( void )
{
	return held_key;
}

bool testkeys_done( void )
{
	return ( next_step >= num_steps ) && ( held_key < 0 );
}

#endif	// DEBUG_ON
