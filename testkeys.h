#ifndef TESTKEYS_INCLUDED
#define TESTKEYS_INCLUDED

/*===================================================================
	testkeys: scripted key presses for unattended GUI tests ( debug builds )

	The keys are pushed into the program's own SDL event queue, so the
	tested program sees normal key events while nothing is sent to the
	desktop or to other programs. Independent of the game code: needs
	only SDL ( 1.2 or 2 ).

	Script: comma separated "<delay ms>:<key>" steps, the delay counts
	from the previous step ( the first one from testkeys_init ).
	"<delay ms>:<key>*<n>" repeats a step n times.
	A key stays down for about 60 ms. Programs that poll the keyboard
	state ( SDL_GetKeyState ) instead of reading key events add
	testkeys_held() to the polled state, since pushed events do not
	change it.
	Keys: up down left right return escape space tab backspace,
	a single letter or digit, or a decimal SDL key code.
	Example: "8000:down,700:down,700:return"
===================================================================*/

#ifdef DEBUG_ON
#include <stdbool.h>

bool testkeys_init( const char * script );	// false: script error ( logged )
void testkeys_process( void );				// call once per frame before polling events
bool testkeys_done( void );
int  testkeys_held( void );					// key that is down now, -1 none
#endif

#endif	// TESTKEYS_INCLUDED
