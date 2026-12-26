/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
// snd_mix.c -- portable code to mix sounds for snd_dma.c

#include "client.h"
#include "snd_local.h"

#ifdef USE_NATIVE_X11
#include "../irix/worker.h"

// The mixer works from its own copy of what is playing, so that it can run on
// another processor while the game starts and moves sounds.  What it doesn't
// copy is only changed after calling S_FinishMixing.
static struct {
	channel_t	channels[MAX_CHANNELS];
	channel_t	loops[MAX_CHANNELS];
	int			numLoops;
	int			paintedtime;
	int			endtime;
	int			rawend[MAX_RAW_STREAMS];
} mix;

static worker_t *mixer;
static qboolean mixWhileDrawing;		// there is a processor for each of the three

static void S_MixJob( void ) {
	S_PaintChannels( mix.endtime );
}

void S_StartMixer( void ) {
	if ( !mixer && Cvar_Get( "s_mixThread", "0", CVAR_ARCHIVE )->integer ) {
		int processors = Worker_NumProcessors();

		mixer = Worker_Create( "Sound mixer", S_MixJob );
		mixWhileDrawing = processors > 2;
		if ( mixer ) {
			Com_Printf( "Sound mixer: %d processors, %s\n", processors, mixWhileDrawing
				? "always in its own thread" : "in its own thread unless r_smp is drawing in one" );
		}
	}
}

void S_StopMixer( void ) {
	Worker_Destroy( mixer );
	mixer = NULL;
}

void S_FinishMixing( void ) {
	Worker_Wait( mixer );
}

void S_MixInBackground( int endtime ) {
	S_FinishMixing();

	Com_Memcpy( mix.channels, s_channels, sizeof( mix.channels ) );
	Com_Memcpy( mix.loops, loop_channels, numLoopChannels * sizeof( mix.loops[0] ) );
	Com_Memcpy( mix.rawend, s_rawend, sizeof( mix.rawend ) );
	mix.numLoops = numLoopChannels;
	mix.paintedtime = s_paintedtime;
	mix.endtime = endtime;
	if ( s_paintedtime < endtime ) {
		s_paintedtime = endtime;
	}

	// With the renderer in a thread of its own, two processors are both busy, and
	// the mixer would only interrupt it.  A video has to have each frame's
	// sound in order.
	if ( mixer && ( mixWhileDrawing || !Cvar_VariableIntegerValue( "r_threadActive" ) ) && !CL_VideoRecording() ) {
		Worker_Run( mixer );
	} else {
		S_MixJob();
	}
}

// from here on, everything uses the copy
#define s_channels		mix.channels
#define loop_channels	mix.loops
#define numLoopChannels	mix.numLoops
#define s_paintedtime	mix.paintedtime
#define s_rawend		mix.rawend
#endif

static portable_samplepair_t paintbuffer[PAINTBUFFER_SIZE];
static int snd_vol;

int*     snd_p;  
int      snd_linear_count;
short*   snd_out;

#if defined(__GNUC__) || !id386

void S_WriteLinearBlastStereo16 (void)
{
	// copies, as the compiler has to assume that writing sound could change these
	const int	*in = snd_p;
	short		*out = snd_out;
	int			i, val, num = snd_linear_count;

	for (i=0 ; i<num ; i++)
	{
		val = in[i]>>8;
		if (val != (short)val)
			val = val > 0 ? 0x7fff : -32768;
		out[i] = val;
	}
}

#else   // MSVC on i386

__declspec( naked ) void S_WriteLinearBlastStereo16 (void)
{
	__asm {

 push edi
 push ebx
 mov ecx,ds:dword ptr[snd_linear_count]
 mov ebx,ds:dword ptr[snd_p]
 mov edi,ds:dword ptr[snd_out]
LWLBLoopTop:
 mov eax,ds:dword ptr[-8+ebx+ecx*4]
 sar eax,8
 cmp eax,07FFFh
 jg LClampHigh
 cmp eax,0FFFF8000h
 jnl LClampDone
 mov eax,0FFFF8000h
 jmp LClampDone
LClampHigh:
 mov eax,07FFFh
LClampDone:
 mov edx,ds:dword ptr[-4+ebx+ecx*4]
 sar edx,8
 cmp edx,07FFFh
 jg LClampHigh2
 cmp edx,0FFFF8000h
 jnl LClampDone2
 mov edx,0FFFF8000h
 jmp LClampDone2
LClampHigh2:
 mov edx,07FFFh
LClampDone2:
 shl edx,16
 and eax,0FFFFh
 or edx,eax
 mov ds:dword ptr[-4+edi+ecx*2],edx
 sub ecx,2
 jnz LWLBLoopTop
 pop ebx
 pop edi
 ret
	}
}

#endif

void S_TransferStereo16 (unsigned long *pbuf, int endtime)
{
	int		lpos;
	int		ls_paintedtime;
	
	snd_p = (int *) paintbuffer;
	ls_paintedtime = s_paintedtime;

	while (ls_paintedtime < endtime)
	{
	// handle recirculating buffer issues
		lpos = ls_paintedtime % dma.fullsamples;

		snd_out = (short *) pbuf + (lpos<<1); // lpos * dma.channels

		snd_linear_count = dma.fullsamples - lpos;
		if (ls_paintedtime + snd_linear_count > endtime)
			snd_linear_count = endtime - ls_paintedtime;

		snd_linear_count <<= 1; // snd_linear_count *= dma.channels

	// write a linear blast of samples
		S_WriteLinearBlastStereo16 ();

		snd_p += snd_linear_count;
		ls_paintedtime += (snd_linear_count>>1); // snd_linear_count / dma.channels

		if( CL_VideoRecording( ) )
			CL_WriteAVIAudioFrame( (byte *)snd_out, snd_linear_count << 1 ); // snd_linear_count * (dma.samplebits/8)
	}
}

/*
===================
S_TransferPaintBuffer

===================
*/
void S_TransferPaintBuffer(int endtime)
{
	int 	out_idx;
	int 	count;
	int 	*p;
	int 	step;
	int		val;
	int		i;
	unsigned long *pbuf;

	pbuf = (unsigned long *)dma.buffer;


	if ( s_testsound->integer ) {
		// write a fixed sine wave
		count = (endtime - s_paintedtime);
		for (i=0 ; i<count ; i++)
			paintbuffer[i].left = paintbuffer[i].right = sin((s_paintedtime+i)*0.1)*20000*256;
	}


	if (dma.samplebits == 16 && dma.channels == 2)
	{	// optimized case
		S_TransferStereo16 (pbuf, endtime);
	}
	else
	{	// general case
		p = (int *) paintbuffer;
		count = (endtime - s_paintedtime) * dma.channels;
		out_idx = ((unsigned int)s_paintedtime * dma.channels) % dma.samples;
		step = 3 - MIN(dma.channels, 2);

		if ((dma.isfloat) && (dma.samplebits == 32))
		{
			float *out = (float *) pbuf;
			for (i=0 ; i<count ; i++)
			{
				if ((i % dma.channels) >= 2)
				{
					val = 0;
				}
				else
				{
					val = *p >> 8;
					p+= step;
				}
				if (val > 0x7fff)
					val = 0x7fff;
				else if (val < -32767)  /* clamp to one less than max to make division max out at -1.0f. */
					val = -32767;
				out[out_idx] = ((float) val) / 32767.0f;
				out_idx = (out_idx + 1) % dma.samples;
			}
		}
		else if (dma.samplebits == 16)
		{
			short *out = (short *) pbuf;
			for (i=0 ; i<count ; i++)
			{
				if ((i % dma.channels) >= 2)
				{
					val = 0;
				}
				else
				{
					val = *p >> 8;
					p+= step;
				}
				if (val > 0x7fff)
					val = 0x7fff;
				else if (val < -32768)
					val = -32768;
				out[out_idx] = val;
				out_idx = (out_idx + 1) % dma.samples;
			}
		}
		else if (dma.samplebits == 8)
		{
			unsigned char *out = (unsigned char *) pbuf;
			for (i=0 ; i<count ; i++)
			{
				if ((i % dma.channels) >= 2)
				{
					val = 0;
				}
				else
				{
					val = *p >> 8;
					p+= step;
				}
				if (val > 0x7fff)
					val = 0x7fff;
				else if (val < -32768)
					val = -32768;
				out[out_idx] = (val>>8) + 128;
				out_idx = (out_idx + 1) % dma.samples;
			}
		}
	}
}


/*
===============================================================================

CHANNEL MIXING

===============================================================================
*/

static void S_PaintChannelFrom16_scalar( channel_t *ch, const sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
	int						data, aoff, boff;
	int						leftvol, rightvol;
	int						i, j;
	portable_samplepair_t	*samp;
	sndBuffer				*chunk;
	short					*samples;
	float					ooff, fdata[2], fdiv, fleftvol, frightvol;

	if (sc->soundChannels <= 0) {
		return;
	}

	samp = &paintbuffer[ bufferOffset ];

	if (ch->doppler) {
		sampleOffset = sampleOffset*ch->oldDopplerScale;
	}

	if ( sc->soundChannels == 2 ) {
		sampleOffset *= sc->soundChannels;

		if ( sampleOffset & 1 ) {
			sampleOffset &= ~1;
		}
	}

	chunk = sc->soundData;
	while (sampleOffset>=SND_CHUNK_SIZE) {
		chunk = chunk->next;
		sampleOffset -= SND_CHUNK_SIZE;
		if (!chunk) {
			chunk = sc->soundData;
		}
	}

	if (!ch->doppler || ch->dopplerScale==1.0f) {
		leftvol = ch->leftvol*snd_vol;
		rightvol = ch->rightvol*snd_vol;

		// as much as there is in each chunk, so that the inner loops are simple
		while ( count > 0 ) {
			const short	*in = chunk->sndChunk + sampleOffset;
			int			run = ( SND_CHUNK_SIZE - sampleOffset ) / sc->soundChannels;
			int			*out = &samp->left;

			if ( run > count ) {
				run = count;
			}
			if ( sc->soundChannels == 2 ) {
				for ( i = 0 ; i < run ; i++, in += 2, out += 2 ) {
					out[0] += ( in[0] * leftvol ) >> 8;
					out[1] += ( in[1] * rightvol ) >> 8;
				}
			} else if ( leftvol == rightvol ) {
				for ( i = 0 ; i < run ; i++, out += 2 ) {
					data = ( in[i] * leftvol ) >> 8;
					out[0] += data;
					out[1] += data;
				}
			} else {
				for ( i = 0 ; i < run ; i++, out += 2 ) {
					data = in[i];
					out[0] += ( data * leftvol ) >> 8;
					out[1] += ( data * rightvol ) >> 8;
				}
			}
			samp += run;
			count -= run;
			sampleOffset = 0;
			chunk = chunk->next;
			if ( !chunk ) {
				chunk = sc->soundData;
			}
		}
	} else {
		fleftvol = ch->leftvol*snd_vol;
		frightvol = ch->rightvol*snd_vol;

		ooff = sampleOffset;
		samples = chunk->sndChunk;
		



		for ( i=0 ; i<count ; i++ ) {

			aoff = ooff;
			ooff = ooff + ch->dopplerScale * sc->soundChannels;
			boff = ooff;
			fdata[0] = fdata[1] = 0;
			for (j=aoff; j<boff; j += sc->soundChannels) {
				if (j == SND_CHUNK_SIZE) {
					chunk = chunk->next;
					if (!chunk) {
						chunk = sc->soundData;
					}
					samples = chunk->sndChunk;
					ooff -= SND_CHUNK_SIZE;
				}
				if ( sc->soundChannels == 2 ) {
					fdata[0] += samples[j&(SND_CHUNK_SIZE-1)];
					fdata[1] += samples[(j+1)&(SND_CHUNK_SIZE-1)];
				} else {
					fdata[0] += samples[j&(SND_CHUNK_SIZE-1)];
					fdata[1] += samples[j&(SND_CHUNK_SIZE-1)];
				}
			}
			if ( boff - aoff == sc->soundChannels ) {
				// the usual case, without the slow divisions
				samp[i].left += fdata[0] * ( fleftvol * ( 1.0f / 256 ) );
				samp[i].right += fdata[1] * ( frightvol * ( 1.0f / 256 ) );
				continue;
			}
			fdiv = 256 * (boff-aoff) / sc->soundChannels;
			samp[i].left += (fdata[0] * fleftvol)/fdiv;
			samp[i].right += (fdata[1] * frightvol)/fdiv;
		}
	}
}

static void S_PaintChannelFrom16( channel_t *ch, const sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
#if idppc_altivec
	if (com_altivec->integer) {
		// must be in a separate translation unit or G3 systems will crash.
		S_PaintChannelFrom16_altivec( paintbuffer, snd_vol, ch, sc, count, sampleOffset, bufferOffset );
		return;
	}
#endif
	S_PaintChannelFrom16_scalar( ch, sc, count, sampleOffset, bufferOffset );
}

void S_PaintChannelFromWavelet( channel_t *ch, sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
	int						data;
	int						leftvol, rightvol;
	int						i;
	portable_samplepair_t	*samp;
	sndBuffer				*chunk;
	short					*samples;

	leftvol = ch->leftvol*snd_vol;
	rightvol = ch->rightvol*snd_vol;

	i = 0;
	samp = &paintbuffer[ bufferOffset ];
	chunk = sc->soundData;
	while (sampleOffset>=(SND_CHUNK_SIZE_FLOAT*4)) {
		chunk = chunk->next;
		sampleOffset -= (SND_CHUNK_SIZE_FLOAT*4);
		i++;
	}

	if (i!=sfxScratchIndex || sfxScratchPointer != sc) {
		decodeWavelet(chunk, sfxScratchBuffer);
		sfxScratchIndex = i;
		sfxScratchPointer = sc;
	}

	samples = sfxScratchBuffer;

	for ( i=0 ; i<count ; i++ ) {
		data  = samples[sampleOffset++];
		samp[i].left += (data * leftvol)>>8;
		samp[i].right += (data * rightvol)>>8;

		if (sampleOffset == SND_CHUNK_SIZE*2) {
			chunk = chunk->next;
			decodeWavelet(chunk, sfxScratchBuffer);
			sfxScratchIndex++;
			sampleOffset = 0;
		}
	}
}

void S_PaintChannelFromADPCM( channel_t *ch, sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
	int						data;
	int						leftvol, rightvol;
	int						i;
	portable_samplepair_t	*samp;
	sndBuffer				*chunk;
	short					*samples;

	leftvol = ch->leftvol*snd_vol;
	rightvol = ch->rightvol*snd_vol;

	i = 0;
	samp = &paintbuffer[ bufferOffset ];
	chunk = sc->soundData;

	if (ch->doppler) {
		sampleOffset = sampleOffset*ch->oldDopplerScale;
	}

	while (sampleOffset>=(SND_CHUNK_SIZE*4)) {
		chunk = chunk->next;
		sampleOffset -= (SND_CHUNK_SIZE*4);
		i++;
	}

	if (i!=sfxScratchIndex || sfxScratchPointer != sc) {
		S_AdpcmGetSamples( chunk, sfxScratchBuffer );
		sfxScratchIndex = i;
		sfxScratchPointer = sc;
	}

	samples = sfxScratchBuffer;

	for ( i=0 ; i<count ; i++ ) {
		data  = samples[sampleOffset++];
		samp[i].left += (data * leftvol)>>8;
		samp[i].right += (data * rightvol)>>8;

		if (sampleOffset == SND_CHUNK_SIZE*4) {
			chunk = chunk->next;
			S_AdpcmGetSamples( chunk, sfxScratchBuffer);
			sampleOffset = 0;
			sfxScratchIndex++;
		}
	}
}

void S_PaintChannelFromMuLaw( channel_t *ch, sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
	int						data;
	int						leftvol, rightvol;
	int						i;
	portable_samplepair_t	*samp;
	sndBuffer				*chunk;
	byte					*samples;
	float					ooff;

	leftvol = ch->leftvol*snd_vol;
	rightvol = ch->rightvol*snd_vol;

	samp = &paintbuffer[ bufferOffset ];
	chunk = sc->soundData;
	while (sampleOffset>=(SND_CHUNK_SIZE*2)) {
		chunk = chunk->next;
		sampleOffset -= (SND_CHUNK_SIZE*2);
		if (!chunk) {
			chunk = sc->soundData;
		}
	}

	if (!ch->doppler) {
		samples = (byte *)chunk->sndChunk + sampleOffset;
		for ( i=0 ; i<count ; i++ ) {
			data  = mulawToShort[*samples];
			samp[i].left += (data * leftvol)>>8;
			samp[i].right += (data * rightvol)>>8;
			samples++;
			if (chunk != NULL && samples == (byte *)chunk->sndChunk+(SND_CHUNK_SIZE*2)) {
				chunk = chunk->next;
				samples = (byte *)chunk->sndChunk;
			}
		}
	} else {
		ooff = sampleOffset;
		samples = (byte *)chunk->sndChunk;
		for ( i=0 ; i<count ; i++ ) {
			data  = mulawToShort[samples[(int)(ooff)]];
			ooff = ooff + ch->dopplerScale;
			samp[i].left += (data * leftvol)>>8;
			samp[i].right += (data * rightvol)>>8;
			if (ooff >= SND_CHUNK_SIZE*2) {
				chunk = chunk->next;
				if (!chunk) {
					chunk = sc->soundData;
				}
				samples = (byte *)chunk->sndChunk;
				ooff = 0.0;
			}
		}
	}
}

/*
===============================================================================

FAST MIXING

Left and right are added in one go, as the two halves of a 64-bit number, so there's
only one multiplication for each sample.  That takes room to grow, so volumes have 6
bits less here.  This is only for the usual kind of sound: mono, at its own pitch.

A carry from one half to the other changes it by less than a thousandth of the
smallest step that can be heard.

===============================================================================
*/

typedef long long	pair_t;		// has to be laid out like portable_samplepair_t

#ifdef Q3_BIG_ENDIAN
#define PAIR( l, r )	( ( (pair_t)(l) << 32 ) + (r) )
#else
#define PAIR( l, r )	( ( (pair_t)(r) << 32 ) + (l) )
#endif

#define PACK_SHIFT		6
#define UNPACK_SHIFT	( 8 - PACK_SHIFT )
#define MOST_VOLUME		65535		// all together, or they could overflow
#define INAUDIBLE		32			// 1/1000 of full scale, -60 dB

static int	packedVolume;			// so far

static void S_PaintPacked( const channel_t *ch, const sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
	pair_t			*out = (pair_t *)( paintbuffer + bufferOffset );
	const sndBuffer	*chunk = sc->soundData;
	int				left = ( ch->leftvol * snd_vol + ( 1 << ( PACK_SHIFT - 1 ) ) ) >> PACK_SHIFT;
	int				right = ( ch->rightvol * snd_vol + ( 1 << ( PACK_SHIFT - 1 ) ) ) >> PACK_SHIFT;
	int				most = left > right ? left : right;
	pair_t			volume = PAIR( left, right );

	while ( sampleOffset >= SND_CHUNK_SIZE ) {
		chunk = chunk->next;
		sampleOffset -= SND_CHUNK_SIZE;
		if ( !chunk ) {
			chunk = sc->soundData;
		}
	}
	while ( count > 0 ) {
		const short	*in = chunk->sndChunk + sampleOffset;
		int			run = SND_CHUNK_SIZE - sampleOffset, i;

		if ( run > count ) {
			run = count;
		}
		// many sounds end in near silence
		if ( chunk->peak * most >= INAUDIBLE << ( 16 - PACK_SHIFT ) ) {
			for ( i = 0 ; i < run ; i++ ) {
				out[i] += in[i] * volume;
			}
		}
		out += run;
		count -= run;
		sampleOffset = 0;
		chunk = chunk->next;
		if ( !chunk ) {
			chunk = sc->soundData;
		}
	}
}

/*
===================
S_PaintOnce

One of the channels.  qfalse if it isn't suitable for packing.
===================
*/
static qboolean S_PaintOnce( channel_t *ch, qboolean loop, int end, qboolean packed ) {
	sfx_t	*sc = ch->thesfx;
	int		ltime = s_paintedtime, count, sampleOffset;

	if ( packed ) {
		int most = ( ( ch->leftvol > ch->rightvol ? ch->leftvol : ch->rightvol ) * snd_vol >> PACK_SHIFT ) + 1;

		if ( sc->soundCompressionMethod || sc->soundChannels != 1 || ch->doppler || snd_vol < 0 ||
			most > MOST_VOLUME - packedVolume ) {
			return qfalse;
		}
		packedVolume += most;
	}
	// we might have to make two passes if it is a looping sound effect and the end
	// of the sample is hit
	do {
		sampleOffset = loop ? ltime % sc->soundLength : ltime - ch->startSample;
		count = end - ltime;
		if ( sampleOffset + count > sc->soundLength ) {
			count = sc->soundLength - sampleOffset;
		}
		if ( count > 0 ) {
			if ( packed ) {
				S_PaintPacked( ch, sc, count, sampleOffset, ltime - s_paintedtime );
			} else if ( sc->soundCompressionMethod == 1 ) {
				S_PaintChannelFromADPCM( ch, sc, count, sampleOffset, ltime - s_paintedtime );
			} else if ( sc->soundCompressionMethod == 2 ) {
				S_PaintChannelFromWavelet( ch, sc, count, sampleOffset, ltime - s_paintedtime );
			} else if ( sc->soundCompressionMethod == 3 ) {
				S_PaintChannelFromMuLaw( ch, sc, count, sampleOffset, ltime - s_paintedtime );
			} else {
				S_PaintChannelFrom16( ch, sc, count, sampleOffset, ltime - s_paintedtime );
			}
			ltime += count;
		}
	} while ( loop && ltime < end );
	return qtrue;
}

/*
===================
S_PaintChannels
===================
*/
void S_PaintChannels( int endtime ) {
	int 	i;
	int 	end;
	int 	stream;
	int		pass;
	qboolean	painted[2 * MAX_CHANNELS];

	if(s_muted->integer)
		snd_vol = 0;
	else
		snd_vol = s_volume->value*255;

//Com_Printf ("%i to %i\n", s_paintedtime, endtime);
	while ( s_paintedtime < endtime ) {
		// if paintbuffer is smaller than DMA buffer
		// we may need to fill it multiple times
		end = endtime;
		if ( endtime - s_paintedtime > PAINTBUFFER_SIZE ) {
			end = s_paintedtime + PAINTBUFFER_SIZE;
		}

		// clear the paint buffer
		// Only what is used: all of it is as large as the cache of an R5000
		Com_Memset(paintbuffer, 0, (end - s_paintedtime) * sizeof (paintbuffer[0]));

		// first the channels that can be packed, then the others
		Com_Memset( painted, 0, sizeof( painted ) );
		packedVolume = 0;
		for ( pass = s_fastMix->integer ? 0 : 1 ; pass < 2 ; pass++ ) {
			for ( i = 0 ; i < MAX_CHANNELS + numLoopChannels ; i++ ) {
				qboolean	loop = i >= MAX_CHANNELS;
				channel_t	*ch = loop ? &loop_channels[i - MAX_CHANNELS] : &s_channels[i];

				if ( painted[i] || !ch->thesfx || ( !ch->leftvol && !ch->rightvol ) ||
					!ch->thesfx->soundData || !ch->thesfx->soundLength ) {
					continue;
				}
				painted[i] = S_PaintOnce( ch, loop, end, pass == 0 );
			}
			if ( pass == 0 && packedVolume ) {
				for ( i = 0 ; i < end - s_paintedtime ; i++ ) {
					paintbuffer[i].left >>= UNPACK_SHIFT;
					paintbuffer[i].right >>= UNPACK_SHIFT;
				}
			}
		}

		// mix any raw samples
		for (stream = 0; stream < MAX_RAW_STREAMS; stream++) {
			if ( s_rawend[stream] >= s_paintedtime ) {
				// copy from the streaming sound source
				const portable_samplepair_t *rawsamples = s_rawsamples[stream];
				const int stop = (end < s_rawend[stream]) ? end : s_rawend[stream];
				for ( i = s_paintedtime ; i < stop ; i++ ) {
					const int s = i&(MAX_RAW_SAMPLES-1);
					paintbuffer[i-s_paintedtime].left += rawsamples[s].left;
					paintbuffer[i-s_paintedtime].right += rawsamples[s].right;
				}
			}
		}

		// transfer out according to DMA format
		S_TransferPaintBuffer( end );
		s_paintedtime = end;
	}
}
