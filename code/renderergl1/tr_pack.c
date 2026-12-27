/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/
// tr_pack.c -- letters, digits and icons together in one texture
//
// Each of them has a texture of its own, and the status bar went from one to the next 18
// times in a frame.  On the O2 that takes longer than drawing them.  This puts each one
// in a shared texture when it's first drawn, and with that, neighbours that are drawn
// the same way end up in one batch.
//
// It looks the same: the pixels are those that the texture of its own got, with a border
// for the filter.  Pictures with mipmaps keep using their own when they're drawn smaller.

#include "tr_local.h"

#ifdef USE_NATIVE_X11

// room for two fonts of 256x256 with borders, and some 90 icons
#define PACK_WIDTH		1024
#define PACK_HEIGHT		512
#define MAX_PICTURE		256
#define MAX_PACKED		16		// ways of drawing them

static image_t			*packImage;
static short			skyline[PACK_WIDTH];		// how far each column is in use
static shader_t			packShaders[MAX_PACKED];
static shaderStage_t	packStages[MAX_PACKED];
static int				numPackShaders;

qboolean				packRegistering;		// the picture that is loaded now is for 2D

/*
================
R_InitPack
================
*/
void R_InitPack( void ) {
	byte	*clear;

	packImage = NULL;
	numPackShaders = 0;
	packRegistering = qfalse;
	Com_Memset( skyline, 0, sizeof( skyline ) );

	if ( !r_packPictures->integer || glConfig.maxTextureSize < PACK_WIDTH ) {
		return;
	}

	clear = ri.Hunk_AllocateTempMemory( PACK_WIDTH * PACK_HEIGHT * 4 );
	Com_Memset( clear, 0, PACK_WIDTH * PACK_HEIGHT * 4 );
	packImage = R_CreateImage( "*pack", clear, PACK_WIDTH, PACK_HEIGHT, IMGTYPE_COLORALPHA,
		IMGFLAG_CLAMPTOEDGE | IMGFLAG_NO_COMPRESSION, 0 );
	ri.Hunk_FreeTempMemory( clear );

	// not the format of the others, but white is white
	tr.whiteImage->pixels = ri.Hunk_Alloc( tr.whiteImage->uploadWidth * tr.whiteImage->uploadHeight * 4, h_low );
	Com_Memset( tr.whiteImage->pixels, 255, tr.whiteImage->uploadWidth * tr.whiteImage->uploadHeight * 4 );
}

/*
================
R_KeepPixels

Called with what is about to be uploaded
================
*/
void R_KeepPixels( image_t *image, const void *data, int width, int height, int internalFormat ) {
	if ( !packRegistering || !packImage || internalFormat != packImage->internalFormat
		|| width > MAX_PICTURE || height > MAX_PICTURE ) {
		return;
	}
	image->pixels = ri.Hunk_Alloc( width * height * 4, h_low );
	Com_Memcpy( image->pixels, data, width * height * 4 );
}

/*
================
RB_FindPlace

The lowest one, and the leftmost of those
================
*/
static qboolean RB_FindPlace( int width, int height, int *px, int *py ) {
	int		x, i, best = PACK_HEIGHT, bestX = 0;

	for ( x = 0 ; x + width <= PACK_WIDTH ; x++ ) {
		int y = 0;

		for ( i = 0 ; i < width && y < best ; i++ ) {
			if ( skyline[x + i] > y ) {
				y = skyline[x + i];
			}
		}
		if ( i == width && y < best ) {
			best = y;
			bestX = x;
		}
	}
	if ( best + height > PACK_HEIGHT ) {
		return qfalse;
	}
	for ( i = 0 ; i < width ; i++ ) {
		skyline[bestX + i] = best + height;
	}
	*px = bestX;
	*py = best;
	return qtrue;
}

/*
================
RB_PackImage
================
*/
static qboolean RB_PackImage( image_t *image ) {
	static unsigned	cell[( MAX_PICTURE + 2 ) * ( MAX_PICTURE + 2 )];
	const unsigned	*in = (const unsigned *)image->pixels;
	const int		width = image->uploadWidth, height = image->uploadHeight;
	int				x, y, px, py;

	if ( !in ) {
		return qfalse;
	}
	image->pixels = NULL;		// only try once
	if ( !RB_FindPlace( width + 2, height + 2, &px, &py ) ) {
		return qfalse;
	}

	// the filter sees what's past the edge like it does in the texture itself
	for ( y = -1 ; y <= height ; y++ ) {
		for ( x = -1 ; x <= width ; x++ ) {
			int fromX = x, fromY = y;

			if ( image->flags & IMGFLAG_CLAMPTOEDGE ) {
				fromX = x < 0 ? 0 : x == width ? width - 1 : x;
				fromY = y < 0 ? 0 : y == height ? height - 1 : y;
			} else {
				fromX = ( x + width ) % width;
				fromY = ( y + height ) % height;
			}
			cell[( y + 1 ) * ( width + 2 ) + x + 1] = in[fromY * width + fromX];
		}
	}

	GL_Bind( packImage );
	qglTexSubImage2D( GL_TEXTURE_2D, 0, px, py, width + 2, height + 2, GL_RGBA, GL_UNSIGNED_BYTE, cell );
	image->packX = px + 1;
	image->packY = py + 1;
	image->packed = qtrue;
	return qtrue;
}

/*
================
RB_FindPackShader

One that draws like this one, from the shared texture
================
*/
static shader_t *RB_FindPackShader( const shader_t *shader ) {
	const shaderStage_t	*stage = shader->stages[0];
	int					i;

	if ( shader->remappedShader || !stage || shader->stages[1] || shader->numDeforms || shader->isSky
		|| shader->multitextureEnv || shader->polygonOffset || shader->numUnfoggedPasses != 1
		|| stage->bundle[0].tcGen != TCGEN_TEXTURE || stage->bundle[0].numTexMods
		|| stage->bundle[0].numImageAnimations > 1 || stage->bundle[0].isVideoMap || stage->bundle[0].isLightmap
		|| stage->bundle[1].image[0] || ( stage->stateBits & GLS_ATEST_BITS )
		|| ( stage->rgbGen != CGEN_IDENTITY_LIGHTING && stage->rgbGen != CGEN_IDENTITY
			&& stage->rgbGen != CGEN_EXACT_VERTEX && stage->rgbGen != CGEN_VERTEX )
		|| ( stage->alphaGen != AGEN_IDENTITY && stage->alphaGen != AGEN_SKIP && stage->alphaGen != AGEN_VERTEX ) ) {
		return NULL;
	}

	for ( i = 0 ; i < numPackShaders ; i++ ) {
		if ( packStages[i].stateBits == stage->stateBits && packStages[i].rgbGen == stage->rgbGen
			&& packStages[i].alphaGen == stage->alphaGen && packShaders[i].cullType == shader->cullType
			&& packShaders[i].optimalStageIteratorFunc == shader->optimalStageIteratorFunc ) {
			return &packShaders[i];
		}
	}
	if ( i == MAX_PACKED ) {
		return NULL;
	}
	numPackShaders++;
	packStages[i] = *stage;
	packStages[i].bundle[0].image[0] = packImage;
	packShaders[i] = *shader;
	packShaders[i].stages[0] = &packStages[i];
	Q_strncpyz( packShaders[i].name, "*pack", sizeof( packShaders[i].name ) );
	return &packShaders[i];
}

/*
================
RB_PackedShader

The shader to draw this with.  Changes s and t from the picture's own to where it is in the
shared texture, if that's the one.
================
*/
shader_t *RB_PackedShader( shader_t *shader, float width, float height, float *s1, float *t1, float *s2, float *t2 ) {
	image_t	*image;

	if ( !packImage || !r_packPictures->integer ) {
		return shader;
	}

	if ( !shader->packTried ) {
		shader->packTried = qtrue;
		shader->packShader = RB_FindPackShader( shader );
	}
	if ( !shader->packShader || shader->remappedShader ) {
		return shader;
	}

	image = shader->stages[0]->bundle[0].image[0];
	if ( *s1 < 0 || *s1 > 1 || *s2 < 0 || *s2 > 1 || *t1 < 0 || *t1 > 1 || *t2 < 0 || *t2 > 1 ) {
		return shader;		// more than once next to each other
	}
	if ( ( image->flags & IMGFLAG_MIPMAP ) && ( gl_filter_max != GL_LINEAR
		|| fabs( width ) < fabs( *s2 - *s1 ) * image->uploadWidth
		|| fabs( height ) < fabs( *t2 - *t1 ) * image->uploadHeight ) ) {
		return shader;
	}
	if ( !image->packed && !RB_PackImage( image ) ) {
		return shader;
	}

	*s1 = ( image->packX + *s1 * image->uploadWidth ) * ( 1.0f / PACK_WIDTH );
	*s2 = ( image->packX + *s2 * image->uploadWidth ) * ( 1.0f / PACK_WIDTH );
	*t1 = ( image->packY + *t1 * image->uploadHeight ) * ( 1.0f / PACK_HEIGHT );
	*t2 = ( image->packY + *t2 * image->uploadHeight ) * ( 1.0f / PACK_HEIGHT );
	return shader->packShader;
}

#endif
