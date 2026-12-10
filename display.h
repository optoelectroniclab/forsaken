#ifndef DISPLAY_INCLUDED
#define DISPLAY_INCLUDED

/*===================================================================
	display: choose the monitor of the game window

	Works with SDL 2 and with SDL 1.2 programs running on sdl12-compat
	( the SDL 1.2 API itself knows only one display ). Also works in
	fullscreen: the window leaves fullscreen, moves and goes back to
	fullscreen on the new monitor. Needs only SDL and DebugPrintf.
===================================================================*/

#include <stdbool.h>

int  display_count( void );						// number of monitors, 1 if unknown
int  display_current( void );					// monitor of the game window, -1 if unknown
bool display_move_to( int index, int w, int h );	// move the window ( size w x h ) to that monitor
const char * display_name( int index );			// "" if unknown

// call before the window is ( re ) created: it opens on monitor 'index'
void display_prepare( int index, int w, int h );

// the monitor the program wants its window on, -1 = no choice ( set from the settings )
extern int display_wanted;

#endif	// DISPLAY_INCLUDED
