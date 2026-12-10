/*===================================================================
	display.c : choose the monitor of the game window ( see display.h )

	With SDL 1.2 the program normally runs on sdl12-compat, which is
	built on SDL 2 and exports SDL12COMPAT_GetWindow. The SDL 2 display
	functions are then looked up at run time in the loaded libraries.
	With the real SDL 1.2 nothing is found and there is only one display.
===================================================================*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "display.h"
#include "util.h"

#if !SDL_VERSION_ATLEAST(2,0,0)
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#endif

#define DISP_FULLSCREEN			0x00000001u	// SDL_WINDOW_FULLSCREEN
#define DISP_FULLSCREEN_DESKTOP	0x00001001u	// SDL_WINDOW_FULLSCREEN_DESKTOP

typedef struct { int x, y, w, h; } disp_rect;	// SDL 2 SDL_Rect

typedef struct
{
	bool	looked_up;
	bool	ok;
	void *	( SDLCALL * get_window )( void );
	int		( SDLCALL * num_displays )( void );
	int		( SDLCALL * display_bounds )( int, disp_rect * );
	const char * ( SDLCALL * display_name )( int );
	int		( SDLCALL * window_display )( void * );
	void	( SDLCALL * set_window_pos )( void *, int, int );
	void	( SDLCALL * get_window_size )( void *, int *, int * );
	Uint32	( SDLCALL * window_flags )( void * );
	int		( SDLCALL * set_fullscreen )( void *, Uint32 );
	int		( SDLCALL * set_env )( const char *, const char *, int );
} disp_api;

static disp_api api;

int display_wanted = -1;

#if SDL_VERSION_ATLEAST(2,0,0)

#include "render.h"
static void * SDLCALL sdl2_window( void ) { return render_info.window; }

static bool lookup( void )
{
	api.get_window		= sdl2_window;
	api.num_displays	= SDL_GetNumVideoDisplays;
	api.display_bounds	= (int ( SDLCALL * )( int, disp_rect * )) SDL_GetDisplayBounds;
	api.display_name	= SDL_GetDisplayName;
	api.window_display	= (int ( SDLCALL * )( void * )) SDL_GetWindowDisplayIndex;
	api.set_window_pos	= (void ( SDLCALL * )( void *, int, int )) SDL_SetWindowPosition;
	api.get_window_size	= (void ( SDLCALL * )( void *, int *, int * )) SDL_GetWindowSize;
	api.window_flags	= (Uint32 ( SDLCALL * )( void * )) SDL_GetWindowFlags;
	api.set_fullscreen	= (int ( SDLCALL * )( void *, Uint32 )) SDL_SetWindowFullscreen;
	api.set_env			= SDL_setenv;
	return true;
}

#else

static void * find_symbol( const char * lib, const char * name )
{
#ifdef _WIN32
	HMODULE m = GetModuleHandleA( lib );
	return m ? (void *) GetProcAddress( m, name ) : NULL;
#else
	(void) lib;
	return dlsym( RTLD_DEFAULT, name );
#endif
}

#define FIND( field, lib, name ) \
	do { *(void **) &api.field = find_symbol( lib, name ); if( !api.field ) { DebugPrintf( "display: %s not found\n", name ); return false; } } while( 0 )

static bool lookup( void )
{
	FIND( get_window,		"SDL.dll",	"SDL12COMPAT_GetWindow" );
	FIND( num_displays,		"SDL2.dll",	"SDL_GetNumVideoDisplays" );
	FIND( display_bounds,	"SDL2.dll",	"SDL_GetDisplayBounds" );
	FIND( display_name,		"SDL2.dll",	"SDL_GetDisplayName" );
	FIND( window_display,	"SDL2.dll",	"SDL_GetWindowDisplayIndex" );
	FIND( set_window_pos,	"SDL2.dll",	"SDL_SetWindowPosition" );
	FIND( get_window_size,	"SDL2.dll",	"SDL_GetWindowSize" );
	FIND( window_flags,		"SDL2.dll",	"SDL_GetWindowFlags" );
	FIND( set_fullscreen,	"SDL2.dll",	"SDL_SetWindowFullscreen" );
	FIND( set_env,			"SDL2.dll",	"SDL_setenv" );
	return true;
}

#endif

static bool have_api( void )
{
	if( !api.looked_up )
	{
		api.looked_up = true;
		api.ok = lookup();
		DebugPrintf( "display: monitor selection %s\n", api.ok ? "available" : "not available" );
	}
	return api.ok;
}

int display_count( void )
{
	int n;
	if( !have_api() ) return 1;
	n = api.num_displays();
	return ( n > 0 ) ? n : 1;
}

int display_current( void )
{
	void * w;
	if( !have_api() ) return -1;
	w = api.get_window();
	return w ? api.window_display( w ) : -1;
}

const char * display_name( int index )
{
	const char * name;
	if( !have_api() ) return "";
	name = api.display_name( index );
	return name ? name : "";
}

// top left corner of a w x h window centred on monitor 'index'
static bool centred_pos( int index, int w, int h, int * x, int * y )
{
	disp_rect b;
	if( api.display_bounds( index, &b ) != 0 ) return false;
	*x = b.x + ( b.w > w ? ( b.w - w ) / 2 : 0 );
	*y = b.y + ( b.h > h ? ( b.h - h ) / 2 : 0 );
	return true;
}

void display_prepare( int index, int w, int h )
{
	char pos[ 32 ];
	int x, y;

	if( !have_api() || index < 0 || index >= display_count() ) return;
	if( !centred_pos( index, w, h, &x, &y ) ) return;
	// read by sdl12-compat when it creates the window
	snprintf( pos, sizeof( pos ), "%d,%d", x, y );
	api.set_env( "SDL_VIDEO_WINDOW_POS", pos, 1 );
}

bool display_move_to( int index, int w, int h )
{
	void *	win;
	Uint32	fs;
	int		x, y, cw, ch;

	if( !have_api() || index < 0 || index >= display_count() ) return false;
	display_prepare( index, w, h );		// for later re-creations of the window
	win = api.get_window();
	if( !win ) return false;
	if( api.window_display( win ) == index ) return true;

	// leave fullscreen, move, go back to fullscreen on the new monitor
	fs = api.window_flags( win ) & DISP_FULLSCREEN_DESKTOP;
	if( fs ) api.set_fullscreen( win, 0 );
	api.get_window_size( win, &cw, &ch );
	if( cw > 0 && ch > 0 ) { w = cw; h = ch; }
	if( centred_pos( index, w, h, &x, &y ) )
		api.set_window_pos( win, x, y );
	if( fs ) api.set_fullscreen( win, fs );

	DebugPrintf( "display: moved window to monitor %d ( %s )%s, now on %d\n", index, display_name( index ),
		fs ? " in fullscreen" : "", api.window_display( win ) );
	return api.window_display( win ) == index;
}
