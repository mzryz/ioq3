/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// profile.c -- a small sampling profiler, for systems without a better one
//
// Set IOQ3_PROFILE to a file name.  From the start of a timedemo, a timer notes which
// instruction is executing, and the file gets one line for each address seen:
// "count address return-address caller library offset-in-library name"
// The caller is where the game itself will carry on when the sample is from a library:
// the first address on the stack that comes after a call in the game's own code.

#ifndef __sgi
#define _GNU_SOURCE
#endif

#include <dlfcn.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <ucontext.h>

#if defined( __sgi )
#ifndef CTX_EPC
#define CTX_SP	29
#define CTX_RA	31
#define CTX_EPC	35
#endif
#define SAMPLE_PC( uc )	( (unsigned long)(uc)->uc_mcontext.gregs[CTX_EPC] )
#define SAMPLE_RA( uc )	( (unsigned long)(uc)->uc_mcontext.gregs[CTX_RA] )
#define SAMPLE_SP( uc )	( (unsigned long)(uc)->uc_mcontext.gregs[CTX_SP] )
extern int _ftext[], _etext[];		// from the linker
#define TEXT_START		( (unsigned long)_ftext )
#define TEXT_END		( (unsigned long)_etext )
#elif defined( __linux__ ) && defined( __x86_64__ )
#define SAMPLE_PC( uc )	( (unsigned long)(uc)->uc_mcontext.gregs[REG_RIP] )
#define SAMPLE_RA( uc )	0ul
#define SAMPLE_SP( uc )	( (unsigned long)(uc)->uc_mcontext.gregs[REG_RSP] )
extern char __executable_start[], etext[];
#define TEXT_START		( (unsigned long)__executable_start )
#define TEXT_END		( (unsigned long)etext )
#endif

void Sys_ProfileStart( void );

#ifdef SAMPLE_PC

#define MAX_SAMPLES	65536

typedef struct {
	unsigned long	pc, ra, caller;
} sample_t;

// the start of what every system's Dl_info looks like
typedef struct {
	const char	*fname;
	void		*fbase;
	const char	*sname;
	void		*saddr;
	long		spare[8];
} libInfo_t;

static sample_t			samples[MAX_SAMPLES];
static volatile int		numSamples;
static volatile int		lostSamples;
static unsigned long	stackBase;		// don't look any further

static int AfterCall( unsigned long address )
{
#ifdef __sgi
	unsigned int code;

	if( address & 3 )
		return 0;
	code = *(const unsigned int *)( address - 8 );
	return ( code >> 26 ) == 3							// jal
		|| ( code & 0xfc00003f ) == 9					// jalr
		|| ( code & 0xfc1f0000 ) == 0x04110000;			// bal
#else
	const unsigned char *code = (const unsigned char *)address;

	return code[-5] == 0xe8 || ( code[-2] == 0xff && ( code[-1] & 0x38 ) == 0x10 )
		|| ( code[-3] == 0xff && ( code[-2] & 0x38 ) == 0x10 ) || ( code[-6] == 0xff && ( code[-5] & 0x38 ) == 0x10 );
#endif
}

#define IN_GAME( address )	( (address) >= TEXT_START + 8 && (address) < TEXT_END )

static unsigned long FindCaller( unsigned long pc, unsigned long ra, unsigned long sp )
{
	const unsigned long *word, *end;

	if( IN_GAME( pc ) )
		return 0;
	if( IN_GAME( ra ) && AfterCall( ra ) )
		return ra;
	// another thread has another stack
	if( ( sp & ( sizeof( *word ) - 1 ) ) || sp >= stackBase || stackBase - sp > 0x100000 )
		return 0;

	word = (const unsigned long *)sp;
	end = (const unsigned long *)stackBase;
	if( end - word > 8192 )
		end = word + 8192;
	for( ; word < end; word++ )
	{
		if( IN_GAME( *word ) && AfterCall( *word ) )
			return *word;
	}
	return 0;
}

static void ProfileTick( int sig, siginfo_t *info, void *context )
{
	ucontext_t *uc = (ucontext_t *)context;

	if( !uc )
		return;
	if( numSamples >= MAX_SAMPLES )
	{
		lostSamples++;
		return;
	}
	samples[ numSamples ].pc = SAMPLE_PC( uc );
	samples[ numSamples ].ra = SAMPLE_RA( uc );
	samples[ numSamples ].caller = FindCaller( SAMPLE_PC( uc ), SAMPLE_RA( uc ), SAMPLE_SP( uc ) );
	numSamples++;
}

static int CompareSamples( const void *a, const void *b )
{
	const sample_t *x = a, *y = b;

	if( x->pc != y->pc )
		return x->pc < y->pc ? -1 : 1;
	if( x->ra != y->ra )
		return x->ra < y->ra ? -1 : 1;
	if( x->caller != y->caller )
		return x->caller < y->caller ? -1 : 1;
	return 0;
}

static const char *landmarks[] = {
	"glBegin", "glEnd", "glVertex3fv", "glTexCoord2fv", "glColor4ubv", "glArrayElement", "glDrawElements",
	"glVertexPointer", "glBindTexture", "glEnable", "glBlendFunc", "glDepthRange", "glFlush", "glTexSubImage2D",
	"glXSwapBuffers", "glLoadMatrixf", "glEnableClientState", "glTexEnvf", "memcpy", "memset", "sin", "cos",
	"sqrt", "atan2", "floor", "lrintf", "qsort", "malloc", "read", "write", "select", "ioctl", "gettimeofday",
	"alWriteFrames", "alGetFilled", "alGetFillable", "XPending", "XSync"
};

static void ProfileWrite( void )
{
	struct itimerval	off;
	int					(*lookup)( void *, void * );
	void				*self;
	FILE				*f;
	int					i, j;

	memset( &off, 0, sizeof( off ) );
	setitimer( ITIMER_PROF, &off, NULL );

	f = fopen( getenv( "IOQ3_PROFILE" ), "w" );
	if( !f )
		return;

	// not every version of IRIX has dladdr
	self = dlopen( NULL, RTLD_LAZY );
	lookup = self ? (int (*)( void *, void * ))dlsym( self, "dladdr" ) : NULL;

	fprintf( f, "# %d samples, %d lost\n", numSamples, lostSamples );
	// some landmarks, for working out what the unknown addresses are
	for( i = 0; self && i < (int)( sizeof( landmarks ) / sizeof( landmarks[0] ) ); i++ )
	{
		void *address = dlsym( self, landmarks[i] );

		if( address )
			fprintf( f, "# at %lx %s\n", (unsigned long)address, landmarks[i] );
	}

	qsort( samples, numSamples, sizeof( samples[0] ), CompareSamples );
	for( i = 0; i < numSamples; i = j )
	{
		libInfo_t	info;

		for( j = i + 1; j < numSamples && !CompareSamples( &samples[i], &samples[j] ); j++ )
			;
		memset( &info, 0, sizeof( info ) );
		if( !lookup || !lookup( (void *)samples[i].pc, &info ) || !info.fname )
		{
			info.fname = "?";
			info.fbase = NULL;
			info.sname = NULL;
		}
		fprintf( f, "%d %lx %lx %lx %s %lx %s\n", j - i, samples[i].pc, samples[i].ra, samples[i].caller,
			info.fname, samples[i].pc - (unsigned long)info.fbase, info.sname ? info.sname : "-" );
	}
	fclose( f );
}

void Sys_ProfileStart( void )
{
	struct sigaction	sa;
	static int			started;
	struct itimerval	tick;
	const char			*path = getenv( "IOQ3_PROFILE" );

	if( started || !path || !*path )
		return;
	started = 1;
	stackBase = (unsigned long)&tick & ~( sizeof( long ) - 1 );

	memset( &sa, 0, sizeof( sa ) );
	sa.sa_sigaction = ProfileTick;
	sa.sa_flags = SA_SIGINFO | SA_RESTART;
	sigemptyset( &sa.sa_mask );
	if( sigaction( SIGPROF, &sa, NULL ) )
		return;

	atexit( ProfileWrite );

	tick.it_interval.tv_sec = tick.it_value.tv_sec = 0;
	tick.it_interval.tv_usec = tick.it_value.tv_usec = 10000;
	setitimer( ITIMER_PROF, &tick, NULL );
	fprintf( stderr, "Profiling to %s\n", path );
}

#else

void Sys_ProfileStart( void )
{
}

#endif
