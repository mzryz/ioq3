/*
vidtest.c -- shows the current video format, or a test picture

Don't use XSGIvcListVideoFormats to list every format, only those that match the
monitor: on VPro that brought down the X server, and the desktop session with it.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XSGIvc.h>

static int WIDTH = 800, HEIGHT = 600;

static int XError( Display *dpy, XErrorEvent *e )
{
	char text[256];

	XGetErrorText( dpy, e->error_code, text, sizeof( text ) );
	printf( "  X error: %s (request %d.%d)\n", text, e->request_code, e->minor_code );
	return 0;
}

static Display *Open( void )
{
	Display *dpy = XOpenDisplay( NULL );

	if( !dpy )
	{
		printf( "Can't open display %s\n", XDisplayName( NULL ) );
		exit( 1 );
	}
	XSetErrorHandler( XError );
	return dpy;
}

static void PrintChannel( Display *dpy, int screen, int channel, char *name )
{
	XSGIvcChannelInfo *c = NULL;

	if( !XSGIvcQueryChannelInfo( dpy, screen, channel, &c ) || !c )
	{
		printf( "channel %d: no information\n", channel );
		return;
	}
	printf( "channel %d: active %d, format %s %dx%d %.2f Hz (swap %.2f Hz), showing %.0fx%.0f from %.0f,%.0f\n",
		channel, (int)c->active, c->vfinfo.name, c->vfinfo.width, c->vfinfo.height,
		c->vfinfo.verticalRetraceRate, c->vfinfo.swapbufferRate,
		c->source.width, c->source.height, c->source.x, c->source.y );
	if( name )
	{
		strncpy( name, c->active ? c->vfinfo.name : "", 255 );
		name[255] = '\0';
	}
	XFree( c );
}

static void ShowPicture( Display *dpy, int screen )
{
	XSetWindowAttributes a;
	Window w;
	GC gc;
	int i;
	const char *s = "TEST PICTURE: can you see the red frame on all four sides?";

	memset( &a, 0, sizeof( a ) );
	a.override_redirect = True;
	a.background_pixel = BlackPixel( dpy, screen );
	w = XCreateWindow( dpy, RootWindow( dpy, screen ), 0, 0, WIDTH, HEIGHT, 0, CopyFromParent,
		InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &a );
	XMapRaised( dpy, w );
	XSync( dpy, False );
	sleep( 1 );

	gc = XCreateGC( dpy, w, 0, NULL );
	XSetForeground( dpy, gc, WhitePixel( dpy, screen ) );
	for( i = 0; i < WIDTH; i += 50 )
		XDrawLine( dpy, w, gc, i, 0, i, HEIGHT );
	for( i = 0; i < HEIGHT; i += 50 )
		XDrawLine( dpy, w, gc, 0, i, WIDTH, i );
	XDrawArc( dpy, w, gc, WIDTH / 2 - 200, HEIGHT / 2 - 200, 400, 400, 0, 360 * 64 );
	XDrawImageString( dpy, w, gc, WIDTH / 2 - 170, HEIGHT / 2, s, strlen( s ) );
	{
		XColor red, exact;

		if( XAllocNamedColor( dpy, DefaultColormap( dpy, screen ), "red", &red, &exact ) )
			XSetForeground( dpy, gc, red.pixel );
	}
	for( i = 0; i < 6; i++ )
		XDrawRectangle( dpy, w, gc, i, i, WIDTH - 1 - 2 * i, HEIGHT - 1 - 2 * i );
	XSync( dpy, False );
}

int main( int argc, char **argv )
{
	Display *dpy = Open();
	int screen = DefaultScreen( dpy );
	char name[256] = "";

	if( argc > 1 && !strcmp( argv[1], "picture" ) )
	{
		if( argc > 4 )
		{
			WIDTH = atoi( argv[3] );
			HEIGHT = atoi( argv[4] );
		}
		ShowPicture( dpy, screen );
		sleep( argc > 2 ? atoi( argv[2] ) : 10 );
		return 0;
	}

	PrintChannel( dpy, screen, 0, name );
	return name[0] ? 0 : 1;
}
