/*
 * hiddenrun - run a GUI program on a separate, invisible Windows desktop,
 * capture its top-level windows with PrintWindow and terminate it.
 * Nothing appears on (or takes focus from) the user's desktop.
 *
 * usage: hiddenrun [-t seconds] [-i seconds] [-o out_prefix] [-k] -- program [args...]
 *   -t  seconds to let the program run before capturing (default 10)
 *   -o  prefix for screenshots: <prefix>_<n>.bmp (default "hiddenrun")
 *   -k  keep the program running (do not terminate it after capturing)
 *   -i  also capture every <i> seconds while running: <prefix>_t<sec>_<n>.bmp
 * Prints the captured windows (title, class, size) and the exit state.
 *
 * build: gcc -O2 -o hiddenrun.exe hiddenrun.c -lgdi32 -luser32
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct { DWORD pid; HWND wins[64]; int n; } enum_ctx;

static BOOL CALLBACK collect( HWND w, LPARAM lp )
{
	enum_ctx *c = (enum_ctx *) lp;
	DWORD pid = 0;
	GetWindowThreadProcessId( w, &pid );
	if( pid == c->pid && IsWindowVisible( w ) && c->n < 64 )
		c->wins[ c->n++ ] = w;
	return TRUE;
}

static int save_bmp( const char *path, HDC dc, HBITMAP bmp, int w, int h )
{
	BITMAPINFOHEADER bi = { sizeof(bi), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
	DWORD size = (DWORD) w * h * 4;
	void *bits = malloc( size );
	FILE *f;
	BITMAPFILEHEADER fh;
	if( !bits ) return 0;
	GetDIBits( dc, bmp, 0, h, bits, (BITMAPINFO *) &bi, DIB_RGB_COLORS );
	f = fopen( path, "wb" );
	if( !f ) { free( bits ); return 0; }
	fh.bfType = 0x4D42; fh.bfReserved1 = fh.bfReserved2 = 0;
	fh.bfOffBits = sizeof(fh) + sizeof(bi);
	fh.bfSize = fh.bfOffBits + size;
	fwrite( &fh, sizeof(fh), 1, f );
	fwrite( &bi, sizeof(bi), 1, f );
	fwrite( bits, size, 1, f );
	fclose( f );
	free( bits );
	return 1;
}

static void capture( HWND w, const char *prefix, int idx )
{
	RECT r; char title[256] = "", cls[128] = "", path[MAX_PATH];
	int ww, hh; HDC sdc, mdc; HBITMAP bmp;
	GetWindowRect( w, &r );
	GetWindowTextA( w, title, sizeof title );
	GetClassNameA( w, cls, sizeof cls );
	ww = r.right - r.left; hh = r.bottom - r.top;
	printf( "window %d: \"%s\" class=%s size=%dx%d\n", idx, title, cls, ww, hh );
	if( ww <= 0 || hh <= 0 ) return;
	sdc = GetDC( NULL );
	mdc = CreateCompatibleDC( sdc );
	bmp = CreateCompatibleBitmap( sdc, ww, hh );
	SelectObject( mdc, bmp );
	if( !PrintWindow( w, mdc, 2 /* PW_RENDERFULLCONTENT */ ) )
		PrintWindow( w, mdc, 0 );
	snprintf( path, sizeof path, "%s_%d.bmp", prefix, idx );
	if( save_bmp( path, mdc, bmp, ww, hh ) ) printf( "  saved %s\n", path );
	DeleteObject( bmp ); DeleteDC( mdc ); ReleaseDC( NULL, sdc );
}

int main( int argc, char **argv )
{
	int secs = 10, keep = 0, i, a = 1, interval = 0, elapsed = 0, step, exited = 0, desk_set = 0;
	char shotprefix[600];
	const char *prefix = "hiddenrun";
	char cmd[8192] = "", deskname[64];
	HDESK desk; STARTUPINFOA si; PROCESS_INFORMATION pi; enum_ctx ctx;
	DWORD code;

	for( ; a < argc; a++ )
	{
		if( !strcmp( argv[a], "-t" ) && a + 1 < argc ) secs = atoi( argv[++a] );
		else if( !strcmp( argv[a], "-o" ) && a + 1 < argc ) prefix = argv[++a];
		else if( !strcmp( argv[a], "-k" ) ) keep = 1;
		else if( !strcmp( argv[a], "-i" ) && a + 1 < argc ) interval = atoi( argv[++a] );
		else if( !strcmp( argv[a], "--" ) ) { a++; break; }
		else break;
	}
	if( a >= argc ) { fprintf( stderr, "usage: hiddenrun [-t s] [-i s] [-o prefix] [-k] -- program [args]\n" ); return 2; }
	for( i = a; i < argc; i++ )
	{
		int q = strchr( argv[i], ' ' ) != NULL;
		if( i > a ) strcat( cmd, " " );
		if( q ) strcat( cmd, "\"" );
		strcat( cmd, argv[i] );
		if( q ) strcat( cmd, "\"" );
	}

	snprintf( deskname, sizeof deskname, "hiddenrun_%lu", GetCurrentProcessId() );
	desk = CreateDesktopA( deskname, NULL, NULL, 0, GENERIC_ALL, NULL );
	if( !desk ) { fprintf( stderr, "CreateDesktop failed: %lu\n", GetLastError() ); return 1; }

	ZeroMemory( &si, sizeof si ); si.cb = sizeof si; si.lpDesktop = deskname;
	if( !CreateProcessA( NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi ) )
	{
		fprintf( stderr, "CreateProcess failed: %lu\n", GetLastError() );
		CloseDesktop( desk ); return 1;
	}
	printf( "started pid %lu on desktop %s: %s\n", pi.dwProcessId, deskname, cmd );
	fflush( stdout );

	/* periodic captures while running ( -i ) */
	while( interval > 0 && elapsed + interval < secs )
	{
		if( WaitForSingleObject( pi.hProcess, interval * 1000 ) == WAIT_OBJECT_0 ) { exited = 1; break; }
		elapsed += interval;
		if( !desk_set ) { desk_set = SetThreadDesktop( desk ); if( !desk_set ) fprintf( stderr, "SetThreadDesktop failed: %lu\n", GetLastError() ); }
		ZeroMemory( &ctx, sizeof ctx ); ctx.pid = pi.dwProcessId;
		EnumDesktopWindows( desk, collect, (LPARAM) &ctx );
		snprintf( shotprefix, sizeof shotprefix, "%s_t%03d", prefix, elapsed );
		for( i = 0; i < ctx.n; i++ ) capture( ctx.wins[i], shotprefix, i );
		fflush( stdout );
	}
	step = secs - elapsed;

	if( exited || WaitForSingleObject( pi.hProcess, step * 1000 ) == WAIT_OBJECT_0 )
	{
		GetExitCodeProcess( pi.hProcess, &code );
		printf( "process exited early with code %lu (0x%lx)\n", code, code );
	}
	else
	{
		/* look at the windows on the hidden desktop */
		ZeroMemory( &ctx, sizeof ctx ); ctx.pid = pi.dwProcessId;
		EnumDesktopWindows( desk, collect, (LPARAM) &ctx );
		if( !desk_set && !SetThreadDesktop( desk ) )
			fprintf( stderr, "SetThreadDesktop failed: %lu\n", GetLastError() );
		printf( "process still running, %d visible window(s)\n", ctx.n );
		for( i = 0; i < ctx.n; i++ ) capture( ctx.wins[i], prefix, i );
		if( !keep )
		{
			TerminateProcess( pi.hProcess, 0xDEAD );
			WaitForSingleObject( pi.hProcess, 5000 );
			printf( "terminated\n" );
		}
	}
	CloseHandle( pi.hThread ); CloseHandle( pi.hProcess );
	CloseDesktop( desk );
	return 0;
}
