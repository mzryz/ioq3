/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// tr_bake.c -- multiplies the light into the walls' textures when a map loads
//
// Without multitexture, a wall is drawn twice: once with its lightmap, and once
// with its texture.  Here each wall gets its own area of a big texture (a page)
// that already has both, so that it only has to be drawn once.  That takes a lot
// of texture memory, so there's a limit.  Whatever doesn't fit, or does more
// than multiply one texture by its lightmap, is drawn as before.
//
// OpenGL swaps textures in and out if they don't all fit, which is far too slow to
// do each frame.  So a page has walls that are near each other, and a view only
// needs some of the pages.
//
// Areas are laid out like the lightmap, scaled up to the detail of the texture.
// Every point of a wall has a place of its own in the lightmap, which isn't true
// of its texture.

#include "tr_local.h"

#ifdef USE_NATIVE_X11
#include "../irix/worker.h"

#ifndef GL_UNSIGNED_SHORT_5_5_5_1
#define GL_UNSIGNED_SHORT_5_5_5_1	0x8034
#endif
#ifndef GL_RGB5_A1
#define GL_RGB5_A1					0x8057
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL		0x813D
#endif
#ifndef GL_TEXTURE_RED_SIZE
#define GL_TEXTURE_RED_SIZE			0x805C
#endif

#define MAX_PAGE_SIZE	1024
#define MAX_PAGES		256
#define MAX_LEVEL		3
#define GUTTER			4		// copies of the edge around each area, for filtering
#define NEARBY			300		// how many areas to try for the gaps in a page
#define ALIGN			4
#define LUXELS			128		// size of a lightmap

typedef struct {
	const image_t	*image;
	int				width, height;
	byte			*data;
} source_t;

typedef struct {
	msurface_t	*surf;
	source_t	*base, *light;
	vec3_t		center;
	float		world;			// size in the world
	float		density;		// texels for each unit of that
	float		fine;			// the same for the texture itself
	float		detail;			// how much of that is kept, 1 = all

	// texel = m * luxel + c, if that's true all over the surface
	qboolean	affine;
	qboolean	aligned;		// texels of the page and the texture coincide
	float		m[2][2], c[2];

	// place on the page = scale * luxel + offset
	float		fullScale[2];
	float		scale[2], offset[2];
	float		minLuxel[2], maxLuxel[2];

	int			width, height;	// including gutters
	int			page, x, y;
} area_t;

// the parts of the different kinds of surfaces that matter here
typedef struct {
	int			numVerts, numIndexes;
	const float	*xyz, *st, *lm;
	int			stride;			// in floats
	const int	*indexes;
	int			gridWidth;		// of a grid, which has no indexes
} mesh_t;

static source_t		*sources;
static int			numSources, maxSources;
static int			skipped[2];
static int			pageSize;		// 512 or 1024
static float		leastDetail;
static image_t		*bakedImages[MAX_PAGES];
static int			numBaked;

static int			statFrames, statPages, statMost, statStart;

/*
================
RB_CountBakedPages

At the end of each frame, to find out how much of the memory a view needs
================
*/
void RB_CountBakedPages( void ) {
	int	i, latest = 0, used = 0;

	for ( i = 0 ; i < numBaked ; i++ ) {
		latest = MAX( latest, bakedImages[i]->frameUsed );
	}
	for ( i = 0 ; i < numBaked ; i++ ) {
		used += bakedImages[i]->frameUsed == latest;
	}
	// the end of loading a map draws every texture once
	if ( used < numBaked && latest > statStart ) {
		statFrames++;
		statPages += used;
		statMost = MAX( statMost, used );
	}
}

void R_ReportBakedPages( void ) {
	if ( statFrames ) {
		ri.Printf( PRINT_ALL, "Baked pages: %d, a frame used %.1f, at most %d\n", numBaked,
			(float)statPages / statFrames, statMost );
	}
	statFrames = statPages = statMost = numBaked = 0;
}

static void *R_BakeAlloc( size_t size ) {
	void *p = calloc( 1, size ? size : 1 );

	if ( !p ) {
		ri.Error( ERR_DROP, "R_BakeLight: out of memory" );
	}
	return p;
}

/*
================
R_GetSource

What was uploaded, after picmip and any colour changes
================
*/
static source_t *R_GetSource( const image_t *image ) {
	source_t	*source;
	int			i;

	for ( i = 0 ; i < numSources ; i++ ) {
		if ( sources[i].image == image ) {
			return &sources[i];
		}
	}
	if ( numSources == maxSources ) {
		return NULL;
	}
	source = &sources[numSources];
	source->image = image;
	source->width = image->uploadWidth;
	source->height = image->uploadHeight;
	source->data = R_BakeAlloc( source->width * source->height * 4 );
	numSources++;

	GL_Bind( (image_t *)image );
	glGetTexImage( GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, source->data );
	return source;
}

/*
================
R_CanBake

Whether a shader only multiplies one texture by the lightmap
================
*/
static qboolean R_CanBake( const shader_t *shader, const image_t **base, const image_t **light ) {
	const shaderStage_t	*stage;
	int					i, blend;

	if ( shader->isSky || shader->defaultShader || shader->remappedShader || shader->numDeforms ||
		shader->polygonOffset || shader->sort != SS_OPAQUE || shader->numUnfoggedPasses != 2 ) {
		return qfalse;
	}
	*base = *light = NULL;
	for ( i = 0 ; i < 2 ; i++ ) {
		const textureBundle_t *bundle;

		stage = shader->stages[i];
		if ( !stage || !stage->active || stage->bundle[1].image[0] || stage->rgbGen != CGEN_IDENTITY ) {
			return qfalse;
		}
		blend = stage->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );
		if ( stage->stateBits & ( GLS_ATEST_BITS | GLS_POLYMODE_LINE | GLS_DEPTHTEST_DISABLE ) ) {
			return qfalse;
		}
		if ( i == 0 && blend && blend != ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO ) ) {
			return qfalse;
		}
		if ( i == 1 && blend != ( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ZERO ) &&
			blend != ( GLS_SRCBLEND_ZERO | GLS_DSTBLEND_SRC_COLOR ) ) {
			return qfalse;
		}

		bundle = &stage->bundle[0];
		if ( bundle->numImageAnimations > 1 || bundle->isVideoMap || bundle->numTexMods || !bundle->image[0] ) {
			return qfalse;
		}
		if ( bundle->isLightmap && bundle->tcGen == TCGEN_LIGHTMAP ) {
			*light = bundle->image[0];
		} else if ( !bundle->isLightmap && bundle->tcGen == TCGEN_TEXTURE &&
			!( bundle->image[0]->flags & IMGFLAG_CLAMPTOEDGE ) ) {
			*base = bundle->image[0];
		}
	}
	return *base && *light;
}

/*
================
R_GetMesh
================
*/
static qboolean R_GetMesh( const msurface_t *surf, mesh_t *mesh ) {
	Com_Memset( mesh, 0, sizeof( *mesh ) );

	switch ( *surf->data ) {
	case SF_FACE: {
		const srfSurfaceFace_t *face = (const srfSurfaceFace_t *)surf->data;

		mesh->numVerts = face->numPoints;
		mesh->numIndexes = face->numIndices;
		mesh->indexes = (const int *)( (const byte *)face + face->ofsIndices );
		mesh->xyz = face->points[0];
		mesh->st = face->points[0] + 3;
		mesh->lm = face->points[0] + 5;
		mesh->stride = VERTEXSIZE;
		return qtrue;
	}
	case SF_GRID: {
		const srfGridMesh_t *grid = (const srfGridMesh_t *)surf->data;

		mesh->gridWidth = grid->width;
		mesh->numVerts = grid->width * grid->height;
		mesh->numIndexes = ( grid->width - 1 ) * ( grid->height - 1 ) * 6;
		mesh->xyz = grid->verts[0].xyz;
		mesh->st = grid->verts[0].st;
		mesh->lm = grid->verts[0].lightmap;
		mesh->stride = sizeof( drawVert_t ) / sizeof( float );
		return qtrue;
	}
	default:
		return qfalse;
	}
}

static int R_MeshIndex( const mesh_t *mesh, int i ) {
	static const int	across[6] = { 0, 0, 1, 1, 0, 1 }, down[6] = { 0, 1, 0, 0, 1, 1 };
	int					quad, corner;

	if ( !mesh->gridWidth ) {
		return mesh->indexes[i];
	}
	quad = i / 6;
	corner = i % 6;
	return ( quad / ( mesh->gridWidth - 1 ) + down[corner] ) * mesh->gridWidth +
		quad % ( mesh->gridWidth - 1 ) + across[corner];
}

/*
================
R_LayOutArea

qfalse if it's too big for a page
================
*/
static qboolean R_LayOutArea( area_t *area, float detail ) {
	int		i, j;

	area->detail = detail;
	for ( j = 0 ; j < 2 ; j++ ) {
		area->scale[j] = MAX( 1, area->fullScale[j] * detail );		// the light needs 1
		area->offset[j] = GUTTER - floor( area->minLuxel[j] * area->scale[j] );
	}

	// If the texture isn't turned, use its own texels instead of blurring them
	area->aligned = qfalse;
	if ( area->affine && detail == 1 ) {
		int swap = fabs( area->m[0][1] ) > fabs( area->m[0][0] );

		if ( fabs( area->m[0][!swap] ) < 1e-3f && fabs( area->m[1][swap] ) < 1e-3f &&
			fabs( area->m[0][swap] ) >= 1 && fabs( area->m[1][!swap] ) >= 1 ) {
			area->aligned = qtrue;
			for ( i = 0 ; i < 2 ; i++ ) {
				int axis = i ^ swap;	// of the page

				area->offset[axis] += area->m[i][axis] > 0 ?
					area->c[i] - floor( area->c[i] ) : ceil( area->c[i] ) - area->c[i];
			}
		}
	}

	area->width = ceil( area->maxLuxel[0] * area->scale[0] + area->offset[0] ) + GUTTER;
	area->height = ceil( area->maxLuxel[1] * area->scale[1] + area->offset[1] ) + GUTTER;
	area->width = ( area->width + ALIGN - 1 ) & ~( ALIGN - 1 );
	area->height = ( area->height + ALIGN - 1 ) & ~( ALIGN - 1 );
	area->density = area->width * area->height / area->world;
	return area->width <= pageSize && area->height <= pageSize;
}

/*
================
R_SizeArea

Takes away detail from a texture that's finer than the limit, or too big for a page
================
*/
static qboolean R_SizeArea( area_t *area, float limit ) {
	float	detail = area->fine > limit ? sqrt( limit / area->fine ) : 1;

	detail = MAX( detail, leastDetail );
	while ( !R_LayOutArea( area, detail ) ) {
		if ( detail <= leastDetail ) {
			return qfalse;
		}
		detail = MAX( detail * 0.95f, leastDetail );
	}
	return qtrue;
}

static double R_SizeAreas( area_t *areas, int numAreas, float limit ) {
	double	total = 0;
	int		i;

	for ( i = 0 ; i < numAreas ; i++ ) {
		R_SizeArea( &areas[i], limit );
		total += areas[i].width * areas[i].height;
	}
	return total;
}

/*
================
R_FitArea

Decides how a surface is laid out, qfalse if it can't be
================
*/
static qboolean R_FitArea( area_t *area ) {
	mesh_t	mesh;
	float	size[2], mean[4], uu, uv, vv, us[2], vs[2], det, error, world, lit, used[2];
	int		i, j, k;

	if ( !R_GetMesh( area->surf, &mesh ) || mesh.numVerts < 3 ) {
		return qfalse;
	}
	size[0] = area->base->width;
	size[1] = area->base->height;

	// the best fit for texels as a function of luxels
	Com_Memset( mean, 0, sizeof( mean ) );
	for ( i = 0 ; i < mesh.numVerts ; i++ ) {
		const float *st = mesh.st + i * mesh.stride, *lm = mesh.lm + i * mesh.stride;

		for ( j = 0 ; j < 2 ; j++ ) {
			float luxel = lm[j] * LUXELS;

			mean[j] += luxel / mesh.numVerts;
			mean[2 + j] += st[j] * size[j] / mesh.numVerts;
			if ( !i || luxel < area->minLuxel[j] ) area->minLuxel[j] = luxel;
			if ( !i || luxel > area->maxLuxel[j] ) area->maxLuxel[j] = luxel;
		}
	}
	uu = uv = vv = us[0] = us[1] = vs[0] = vs[1] = 0;
	for ( i = 0 ; i < mesh.numVerts ; i++ ) {
		const float *st = mesh.st + i * mesh.stride, *lm = mesh.lm + i * mesh.stride;
		float		u = lm[0] * LUXELS - mean[0], v = lm[1] * LUXELS - mean[1];

		uu += u * u;
		uv += u * v;
		vv += v * v;
		for ( j = 0 ; j < 2 ; j++ ) {
			us[j] += u * ( st[j] * size[j] - mean[2 + j] );
			vs[j] += v * ( st[j] * size[j] - mean[2 + j] );
		}
	}
	det = uu * vv - uv * uv;
	if ( det <= 1e-4f * uu * vv || uu <= 0 || vv <= 0 ) {
		return qfalse;
	}
	for ( j = 0 ; j < 2 ; j++ ) {
		area->m[j][0] = ( us[j] * vv - vs[j] * uv ) / det;
		area->m[j][1] = ( vs[j] * uu - us[j] * uv ) / det;
		area->c[j] = mean[2 + j] - area->m[j][0] * mean[0] - area->m[j][1] * mean[1];
	}
	error = 0;
	for ( i = 0 ; i < mesh.numVerts ; i++ ) {
		const float *st = mesh.st + i * mesh.stride, *lm = mesh.lm + i * mesh.stride;

		for ( j = 0 ; j < 2 ; j++ ) {
			float off = fabs( area->m[j][0] * lm[0] * LUXELS + area->m[j][1] * lm[1] * LUXELS +
				area->c[j] - st[j] * size[j] );

			if ( off > error ) error = off;
		}
	}
	area->affine = error < 0.1f;

	// as many texels as the texture has
	world = lit = used[0] = used[1] = 0;
	VectorClear( area->center );
	for ( i = 0 ; i < mesh.numVerts ; i++ ) {
		VectorMA( area->center, 1.0f / mesh.numVerts, mesh.xyz + i * mesh.stride, area->center );
	}
	for ( i = 0 ; i + 2 < mesh.numIndexes ; i += 3 ) {
		vec3_t		edge[2], cross;
		float		l[2][2], s[2][2], d, a;
		const float	*xyz[3], *st[3], *lm[3];

		for ( k = 0 ; k < 3 ; k++ ) {
			int v = R_MeshIndex( &mesh, i + k ) * mesh.stride;

			xyz[k] = mesh.xyz + v;
			st[k] = mesh.st + v;
			lm[k] = mesh.lm + v;
		}
		VectorSubtract( xyz[1], xyz[0], edge[0] );
		VectorSubtract( xyz[2], xyz[0], edge[1] );
		CrossProduct( edge[0], edge[1], cross );
		a = VectorLength( cross ) * 0.5f;
		world += a;
		for ( k = 0 ; k < 2 ; k++ ) {
			for ( j = 0 ; j < 2 ; j++ ) {
				l[k][j] = ( lm[k + 1][j] - lm[0][j] ) * LUXELS;
				s[k][j] = ( st[k + 1][j] - st[0][j] ) * size[j];
			}
		}
		d = l[0][0] * l[1][1] - l[0][1] * l[1][0];
		lit += fabs( d ) * 0.5f;
		if ( area->affine || fabs( d ) < 1e-3f ) {
			continue;
		}
		used[0] += a * sqrt( Square( ( s[0][0] * l[1][1] - s[1][0] * l[0][1] ) / d ) +
			Square( ( s[0][1] * l[1][1] - s[1][1] * l[0][1] ) / d ) );
		used[1] += a * sqrt( Square( ( s[1][0] * l[0][0] - s[0][0] * l[1][0] ) / d ) +
			Square( ( s[1][1] * l[0][0] - s[0][1] * l[1][0] ) / d ) );
	}
	if ( world <= 0 ) {
		return qfalse;
	}
	for ( j = 0 ; j < 2 ; j++ ) {
		area->fullScale[j] = area->affine ? sqrt( Square( area->m[0][j] ) + Square( area->m[1][j] ) ) : used[j] / world;
	}
	area->world = world;
	area->fine = area->fullScale[0] * area->fullScale[1] * lit / world;
	return R_SizeArea( area, 0 );
}

static int R_CompareDensity( const void *a, const void *b ) {
	const area_t	*x = a, *y = b;

	return x->density < y->density ? -1 : x->density > y->density;
}

static int R_CompareHeight( const void *a, const void *b ) {
	const area_t	*x = a, *y = b;

	return x->height != y->height ? y->height - x->height : y->width - x->width;
}

// How far down each column of the page that's being filled is taken
static int	columns[MAX_PAGE_SIZE / ALIGN];

static qboolean R_PackArea( area_t *area, int page ) {
	int		num = pageSize / ALIGN, w = area->width / ALIGN;
	int		x, i, best = -1, bestY = pageSize - area->height + 1;

	for ( x = 0 ; x + w <= num ; x++ ) {
		int y = 0;

		for ( i = x + w - 1 ; i >= x ; i-- ) {
			if ( columns[i] > y ) {
				y = columns[i];
				if ( y >= bestY ) {
					break;
				}
			}
		}
		if ( i >= x ) {
			x = i;		// nothing that covers this column will do
			continue;
		}
		bestY = y;
		best = x;
		if ( !y ) {
			break;
		}
	}
	if ( best < 0 ) {
		return qfalse;
	}
	for ( i = best ; i < best + w ; i++ ) {
		columns[i] = bestY + area->height;
	}
	area->page = page;
	area->x = best * ALIGN;
	area->y = bestY;
	return qtrue;
}

/*
================
R_PackPage

Starts a page with areas that are sorted by height.  qfalse if they don't all fit.
================
*/
static qboolean R_PackPage( area_t *areas, int numAreas, int page ) {
	int		i;

	Com_Memset( columns, 0, sizeof( columns ) );
	for ( i = 0 ; i < numAreas ; i++ ) {
		if ( !R_PackArea( &areas[i], page ) ) {
			return qfalse;
		}
	}
	return qtrue;
}

static int	sortAxis;

static int R_CompareCenter( const void *a, const void *b ) {
	const area_t	*x = a, *y = b;

	return x->center[sortAxis] < y->center[sortAxis] ? -1 : x->center[sortAxis] > y->center[sortAxis];
}

/*
================
R_OrderAreas

Puts areas that are near each other in the world next to each other in the list
================
*/
static void R_OrderAreas( area_t *areas, int numAreas ) {
	vec3_t	bounds[2];
	int		i;

	while ( numAreas > 2 ) {
		ClearBounds( bounds[0], bounds[1] );
		for ( i = 0 ; i < numAreas ; i++ ) {
			AddPointToBounds( areas[i].center, bounds[0], bounds[1] );
		}
		sortAxis = 0;
		for ( i = 1 ; i < 3 ; i++ ) {
			if ( bounds[1][i] - bounds[0][i] > bounds[1][sortAxis] - bounds[0][sortAxis] ) {
				sortAxis = i;
			}
		}
		qsort( areas, numAreas, sizeof( *areas ), R_CompareCenter );
		R_OrderAreas( areas, numAreas / 2 );
		areas += numAreas / 2;
		numAreas -= numAreas / 2;
	}
}

/*
================
R_PackAreas

Fills one page after another with as much as fits.  Returns the number of areas
that found a place.
================
*/
static int R_PackAreas( area_t *areas, int numAreas, int maxPages, int *numPages ) {
	area_t	*trial = R_BakeAlloc( numAreas * sizeof( *trial ) );
	int		done = 0;

	R_OrderAreas( areas, numAreas );
	for ( *numPages = 0 ; done < numAreas && *numPages < maxPages ; ( *numPages )++ ) {
		int		fits = 0, fails, count;
		double	total = 0;

		for ( fails = 0 ; done + fails < numAreas && total <= pageSize * pageSize ; fails++ ) {
			total += areas[done + fails].width * areas[done + fails].height;
		}
		fails++;
		while ( fits + 1 < fails ) {
			count = ( fits + fails ) / 2;
			Com_Memcpy( trial, areas + done, count * sizeof( *trial ) );
			qsort( trial, count, sizeof( *trial ), R_CompareHeight );
			if ( R_PackPage( trial, count, *numPages ) ) {
				fits = count;
			} else {
				fails = count;
			}
		}
		qsort( areas + done, fits, sizeof( *areas ), R_CompareHeight );
		R_PackPage( areas + done, fits, *numPages );
		done += fits;

		// the next ones that are small enough go in the gaps
		for ( count = done ; count < numAreas && count < done + NEARBY ; count++ ) {
			area_t	area = areas[count];

			if ( R_PackArea( &area, *numPages ) ) {
				memmove( areas + done + 1, areas + done, ( count - done ) * sizeof( *areas ) );
				areas[done++] = area;
			}
		}
	}
	free( trial );
	return done;
}

/*
================
R_MapTexels

For surfaces whose texture is bent: finds the texel for each point of the area
================
*/
static void R_MapTexels( const area_t *area, float *map, byte *filled ) {
	mesh_t	mesh;
	int		i, k, x, y, pass;
	int		w = area->width, h = area->height;

	R_GetMesh( area->surf, &mesh );
	Com_Memset( filled, 0, w * h );
	for ( i = 0 ; i + 2 < mesh.numIndexes ; i += 3 ) {
		float	p[3][2], s[3][2], d;
		int		x0 = w, x1 = -1, y0 = h, y1 = -1;

		for ( k = 0 ; k < 3 ; k++ ) {
			int v = R_MeshIndex( &mesh, i + k ) * mesh.stride;

			p[k][0] = mesh.lm[v] * LUXELS * area->scale[0] + area->offset[0];
			p[k][1] = mesh.lm[v + 1] * LUXELS * area->scale[1] + area->offset[1];
			s[k][0] = mesh.st[v] * area->base->width;
			s[k][1] = mesh.st[v + 1] * area->base->height;
			x0 = MIN( x0, (int)p[k][0] - 1 );
			x1 = MAX( x1, (int)p[k][0] + 1 );
			y0 = MIN( y0, (int)p[k][1] - 1 );
			y1 = MAX( y1, (int)p[k][1] + 1 );
		}
		d = ( p[1][0] - p[0][0] ) * ( p[2][1] - p[0][1] ) - ( p[2][0] - p[0][0] ) * ( p[1][1] - p[0][1] );
		if ( fabs( d ) < 1e-3f ) {
			continue;
		}
		x0 = MAX( x0, 0 );
		y0 = MAX( y0, 0 );
		x1 = MIN( x1, w - 1 );
		y1 = MIN( y1, h - 1 );
		for ( y = y0 ; y <= y1 ; y++ ) {
			for ( x = x0 ; x <= x1 ; x++ ) {
				float	px = x + 0.5f - p[0][0], py = y + 0.5f - p[0][1];
				float	b1 = ( px * ( p[2][1] - p[0][1] ) - py * ( p[2][0] - p[0][0] ) ) / d;
				float	b2 = ( py * ( p[1][0] - p[0][0] ) - px * ( p[1][1] - p[0][1] ) ) / d;

				if ( b1 < -0.001f || b2 < -0.001f || b1 + b2 > 1.001f ) {
					continue;
				}
				k = y * w + x;
				map[k * 2] = s[0][0] + b1 * ( s[1][0] - s[0][0] ) + b2 * ( s[2][0] - s[0][0] );
				map[k * 2 + 1] = s[0][1] + b1 * ( s[1][1] - s[0][1] ) + b2 * ( s[2][1] - s[0][1] );
				filled[k] = 1;
			}
		}
	}

	// spread the edges outwards
	for ( pass = 1 ; pass <= GUTTER + ALIGN + 1 ; pass++ ) {
		static const int dx[4] = { -1, 1, 0, 0 }, dy[4] = { 0, 0, -1, 1 };

		for ( y = 0 ; y < h ; y++ ) {
			for ( x = 0 ; x < w ; x++ ) {
				if ( filled[y * w + x] ) {
					continue;
				}
				for ( k = 0 ; k < 4 ; k++ ) {
					int nx = x + dx[k], ny = y + dy[k], n = ny * w + nx;

					if ( nx >= 0 && nx < w && ny >= 0 && ny < h && filled[n] && filled[n] <= pass ) {
						map[( y * w + x ) * 2] = map[n * 2];
						map[( y * w + x ) * 2 + 1] = map[n * 2 + 1];
						filled[y * w + x] = pass + 1;
						break;
					}
				}
			}
		}
	}
}

/*
================
R_LightRow

One row of the lightmap, scaled up the way that OpenGL would.  8.8 fixed point.
================
*/
static void R_LightRow( const area_t *area, int y, int *out ) {
	const byte	*rows[2];
	int			row[LUXELS][3];
	float		v, step;
	int			i, k, y0, fy, u = 0, du, lo, hi;

	v = ( y + 0.5f - area->offset[1] ) / area->scale[1];
	v = Com_Clamp( area->minLuxel[1], area->maxLuxel[1], v ) - 0.5f;
	v = Com_Clamp( 0, LUXELS - 1, v );
	y0 = (int)v;
	fy = (int)( ( v - y0 ) * 256 );
	rows[0] = area->light->data + y0 * LUXELS * 4;
	rows[1] = area->light->data + MIN( y0 + 1, LUXELS - 1 ) * LUXELS * 4;
	for ( i = 0 ; i < LUXELS ; i++ ) {
		for ( k = 0 ; k < 3 ; k++ ) {
			row[i][k] = rows[0][i * 4 + k] * ( 256 - fy ) + rows[1][i * 4 + k] * fy;
		}
	}

	step = 65536.0f / area->scale[0];
	du = (int)step;
	lo = (int)( Com_Clamp( 0, LUXELS - 1, area->minLuxel[0] - 0.5f ) * 65536 );
	hi = (int)( Com_Clamp( 0, LUXELS - 1, area->maxLuxel[0] - 0.5f ) * 65536 );
	for ( i = 0 ; i < area->width ; i++, out += 3 ) {
		int x0, x1, fx;

		// start afresh now and then, so that rounding doesn't add up
		if ( !( i & 63 ) ) {
			u = (int)( ( ( i + 0.5f - area->offset[0] ) / area->scale[0] - 0.5f ) * 65536 );
		} else {
			u += du;
		}
		x0 = u < lo ? lo : u > hi ? hi : u;
		fx = ( x0 >> 8 ) & 255;
		x0 >>= 16;
		x1 = x0 < LUXELS - 1 ? x0 + 1 : x0;
		for ( k = 0 ; k < 3 ; k++ ) {
			out[k] = ( row[x0][k] * ( 256 - fx ) + row[x1][k] * fx ) >> 8;
		}
	}
}

// a texel times the light, which has 8 extra bits, without dividing by 255 * 256
#define LIT( texel, light )	( ( (unsigned)( ( texel ) * ( light ) ) * 257u + 0x800000u ) >> 24 )

/*
================
R_BakeArea
================
*/
static void R_BakeArea( const area_t *area, byte *page, float *map, byte *filled ) {
	const byte	*data = area->base->data;
	const int	*texels = (const int *)data;
	int			maskS = area->base->width - 1, maskT = area->base->height - 1;
	int			width = area->base->width;
	int			light[MAX_PAGE_SIZE * 3];
	int			x, y, k;

	if ( !area->affine ) {
		R_MapTexels( area, map, filled );
	}
	for ( y = 0 ; y < area->height ; y++ ) {
		byte	*out = page + ( ( area->y + y ) * pageSize + area->x ) * 4;
		int		*l = light;
		float	s = 0, t = 0, ds = 0, dt = 0;
		int		fixS, fixT, stepS, stepT;

		R_LightRow( area, y, light );
		if ( area->affine ) {
			float v = ( y + 0.5f - area->offset[1] ) / area->scale[1];
			float u = ( 0.5f - area->offset[0] ) / area->scale[0];

			s = area->m[0][0] * u + area->m[0][1] * v + area->c[0];
			t = area->m[1][0] * u + area->m[1][1] * v + area->c[1];
			ds = area->m[0][0] / area->scale[0];
			dt = area->m[1][0] / area->scale[0];
		}

		if ( area->aligned ) {
			// each step is a whole texel, along s or t
			int is = (int)floor( s ), it = (int)floor( t );
			int stepS = ds > 0.5f ? 1 : ds < -0.5f ? -1 : 0, stepT = dt > 0.5f ? 1 : dt < -0.5f ? -1 : 0;

			for ( x = 0 ; x < area->width ; x++, out += 4, l += 3, is += stepS, it += stepT ) {
				const byte *in = (const byte *)&texels[( it & maskT ) * width + ( is & maskS )];

				out[0] = LIT( in[0], l[0] );
				out[1] = LIT( in[1], l[1] );
				out[2] = LIT( in[2], l[2] );
				out[3] = 255;
			}
			continue;
		}

		fixS = (int)floor( ( s - 0.5f ) * 4096 );
		fixT = (int)floor( ( t - 0.5f ) * 4096 );
		stepS = (int)floor( ds * 4096 + 0.5f );
		stepT = (int)floor( dt * 4096 + 0.5f );
		for ( x = 0 ; x < area->width ; x++, out += 4, l += 3 ) {
			const byte	*in[4];
			int			fs, ft, is, it, wt[4];

			if ( area->affine ) {
				is = ( fixS + stepS * x ) >> 4;
				it = ( fixT + stepT * x ) >> 4;
			} else {
				k = y * area->width + x;
				if ( !filled[k] ) {
					continue;
				}
				is = (int)floor( ( map[k * 2] - 0.5f ) * 256 );
				it = (int)floor( ( map[k * 2 + 1] - 0.5f ) * 256 );
			}
			fs = is & 255;
			ft = it & 255;
			is >>= 8;
			it >>= 8;
			in[0] = data + ( ( it & maskT ) * width + ( is & maskS ) ) * 4;
			in[1] = data + ( ( it & maskT ) * width + ( ( is + 1 ) & maskS ) ) * 4;
			in[2] = data + ( ( ( it + 1 ) & maskT ) * width + ( is & maskS ) ) * 4;
			in[3] = data + ( ( ( it + 1 ) & maskT ) * width + ( ( is + 1 ) & maskS ) ) * 4;
			wt[0] = ( 256 - fs ) * ( 256 - ft );
			wt[1] = fs * ( 256 - ft );
			wt[2] = ( 256 - fs ) * ft;
			wt[3] = fs * ft;
			for ( k = 0 ; k < 3 ; k++ ) {
				int c = ( in[0][k] * wt[0] + in[1][k] * wt[1] + in[2][k] * wt[2] + in[3][k] * wt[3] + 32768 ) >> 16;

				out[k] = LIT( c, l[k] );
			}
			out[3] = 255;
		}
	}
}

/*
================
R_UploadPage
================
*/
static void R_UploadPage( byte *page, unsigned short *packed, qboolean deep ) {
	// spreads what 5 bits can't show over neighbouring pixels
	static const byte dither[4][4] = { { 0, 4, 1, 5 }, { 6, 2, 7, 3 }, { 1, 5, 0, 4 }, { 7, 3, 6, 2 } };
	int		level, size, x, y, k;

	for ( level = 0, size = pageSize ; level <= MAX_LEVEL ; level++, size >>= 1 ) {
		if ( level ) {
			const byte	*in = page;
			byte		*out = page;
			int			row = size * 2 * 4;

			for ( y = 0 ; y < size ; y++, in += row ) {
				for ( x = 0 ; x < size ; x++, in += 8, out += 4 ) {
					for ( k = 0 ; k < 3 ; k++ ) {
						out[k] = ( in[k] + in[k + 4] + in[k + row] + in[k + row + 4] + 2 ) >> 2;
					}
				}
			}
		}
		if ( deep ) {
			qglTexImage2D( GL_TEXTURE_2D, level, GL_RGB8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, page );
		} else {
			const byte		*in = page;
			unsigned short	*out = packed;

			for ( y = 0 ; y < size ; y++ ) {
				for ( x = 0 ; x < size ; x++, in += 4 ) {
					int d = dither[y & 3][x & 3];
					// 0-255 to 0-31, in eighths
					int r = ( ( in[0] * 249 + 128 ) / 256 + d ) >> 3;
					int g = ( ( in[1] * 249 + 128 ) / 256 + d ) >> 3;
					int b = ( ( in[2] * 249 + 128 ) / 256 + d ) >> 3;

					*out++ = (unsigned short)( r << 11 | g << 6 | b << 1 | 1 );
				}
			}
			qglTexImage2D( GL_TEXTURE_2D, level, GL_RGB5_A1, size, size, 0, GL_RGBA,
				GL_UNSIGNED_SHORT_5_5_5_1, packed );
		}
	}
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, MAX_LEVEL );
}

/*
================
R_UseArea

Points a surface at its place on the page
================
*/
static void R_UseArea( const area_t *area, shader_t *shader ) {
	mesh_t	mesh;
	int		i, j;

	R_GetMesh( area->surf, &mesh );
	for ( i = 0 ; i < mesh.numVerts ; i++ ) {
		float		*st = (float *)mesh.st + i * mesh.stride;
		const float	*lm = mesh.lm + i * mesh.stride;

		for ( j = 0 ; j < 2 ; j++ ) {
			st[j] = ( lm[j] * LUXELS * area->scale[j] + area->offset[j] + ( j ? area->y : area->x ) ) / pageSize;
		}
	}
	area->surf->shader = shader;
}

// One processor fills a page while the other uploads the one before
static struct {
	const area_t	*areas;
	int				numAreas, page;
	byte			*out;
	float			*map;
	byte			*filled;
} job;

static void R_BakePage( void ) {
	int i;

	Com_Memset( job.out, 0, pageSize * pageSize * 4 );
	for ( i = 0 ; i < job.numAreas ; i++ ) {
		if ( job.areas[i].page == job.page ) {
			R_BakeArea( &job.areas[i], job.out, job.map, job.filled );
		}
	}
}

static void R_StartPage( worker_t *worker, int page, byte *out ) {
	job.page = page;
	job.out = out;
	if ( worker ) {
		Worker_Run( worker );
	} else {
		R_BakePage();
	}
}

/*
================
R_BakeLight
================
*/
void R_BakeLight( world_t *world ) {
	area_t			*areas;
	byte			*pages[2];
	worker_t		*worker;
	unsigned short	*packed;
	GLint			bits = 0;
	int				numAreas = 0, numPages = 0, i, p, start, prepared, baked;
	int				maxPages, pageBytes, want, kept;
	double			total = 0, needed = 0, worldAll = 0, worldBaked = 0, detailAll = 0, space;
	float			finest = 0, fill;
	int				reduced = 0;
	qboolean		deep = r_bakeLight->integer > 1;

	R_ReportBakedPages();
	leastDetail = Com_Clamp( 0.25f, 1, r_bakeDetail->value );
	pageSize = r_bakePage->integer > 512 ? 1024 : 512;
	if ( !r_bakeLight->integer || r_vertexLight->integer || r_fullbright->integer || r_lightmap->integer ||
		r_singleShader->integer || !tr.lightmaps || glConfig.maxTextureSize < pageSize ) {
		return;
	}
	start = ri.Milliseconds();
	R_IssuePendingRenderCommands();
	R_TakeContext();

	Com_Memset( skipped, 0, sizeof( skipped ) );
	numSources = 0;
	maxSources = tr.numImages;
	sources = R_BakeAlloc( maxSources * sizeof( *sources ) );
	areas = R_BakeAlloc( world->numsurfaces * sizeof( *areas ) );

	for ( i = 0 ; i < world->numsurfaces ; i++ ) {
		msurface_t		*surf = &world->surfaces[i];
		const image_t	*base, *light;
		area_t			*area = &areas[numAreas];

		if ( *surf->data != SF_FACE && *surf->data != SF_GRID ) {
			continue;
		}
		if ( !R_CanBake( surf->shader, &base, &light ) ) {
			skipped[0]++;
			continue;
		}
		Com_Memset( area, 0, sizeof( *area ) );
		area->surf = surf;
		area->base = R_GetSource( base );
		area->light = R_GetSource( light );
		if ( !area->base || !area->light || area->light->width != LUXELS || area->light->height != LUXELS ||
			!R_FitArea( area ) ) {
			skipped[1]++;
			continue;
		}
		numAreas++;
	}

	// keep to the limit by leaving out what takes the most for its size
	pageBytes = pageSize * pageSize * ( deep ? 4 : 2 );
	pageBytes += pageBytes / 3;
	maxPages = Com_Clamp( 1, MAX_PAGES, r_bakeMegs->value * 1024 * 1024 / pageBytes );
	space = (double)maxPages * pageSize * pageSize;
	for ( i = 0 ; i < numAreas ; i++ ) {
		worldAll += areas[i].world;
		finest = MAX( finest, areas[i].fine );
	}
	want = kept = numAreas;
	needed = R_SizeAreas( areas, numAreas, finest );
	for ( fill = 0.94f ; fill > 0.8f ; fill -= 0.03f ) {
		// the finest limit that fits
		float	low = 0, high = finest;

		if ( R_SizeAreas( areas, numAreas, finest ) > fill * space ) {
			for ( i = 0 ; i < 10 ; i++ ) {
				float middle = ( low + high ) * 0.5f;

				if ( R_SizeAreas( areas, numAreas, middle ) > fill * space ) {
					high = middle;
				} else {
					low = middle;
				}
			}
			total = R_SizeAreas( areas, numAreas, low );
		}
		if ( total > fill * space ) {
			break;		// not even with the least detail
		}
		kept = R_PackAreas( areas, numAreas, maxPages, &numPages );
		if ( kept == numAreas ) {
			break;
		}
	}
	if ( !numPages || kept < numAreas ) {
		// leave out what takes the most for its size
		R_SizeAreas( areas, numAreas, 0 );
		qsort( areas, numAreas, sizeof( *areas ), R_CompareDensity );
		for ( kept = 0, total = 0 ; kept < numAreas ; kept++ ) {
			total += areas[kept].width * areas[kept].height;
			if ( total > 0.94 * space ) {
				break;
			}
		}
		kept = R_PackAreas( areas, kept, maxPages, &numPages );
	}
	for ( i = 0 ; i < kept ; i++ ) {
		detailAll += areas[i].detail * areas[i].world;
		reduced += areas[i].detail < 1;
	}
	prepared = ri.Milliseconds();

	pages[0] = R_BakeAlloc( pageSize * pageSize * 4 );
	pages[1] = R_BakeAlloc( pageSize * pageSize * 4 );
	packed = R_BakeAlloc( pageSize * pageSize * sizeof( *packed ) );
	job.map = R_BakeAlloc( pageSize * pageSize * 2 * sizeof( *job.map ) );
	job.filled = R_BakeAlloc( pageSize * pageSize );
	job.areas = areas;
	job.numAreas = kept;
	worker = Worker_Create( "Baking", R_BakePage );
	if ( numPages ) {
		R_StartPage( worker, 0, pages[0] );
	}
	for ( p = 0 ; p < numPages ; p++ ) {
		static byte	blank[4] = { 0, 0, 0, 255 };
		image_t		*image;

		Worker_Wait( worker );
		if ( p + 1 < numPages ) {
			R_StartPage( worker, p + 1, pages[( p + 1 ) & 1] );
		}
		image = R_CreateImage( va( "*baked%d", p ), blank, 1, 1, IMGTYPE_COLORALPHA,
			IMGFLAG_MIPMAP | IMGFLAG_NOLIGHTSCALE | IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, 0 );
		GL_Bind( image );
		R_UploadPage( pages[p & 1], packed, deep );
		image->width = image->height = image->uploadWidth = image->uploadHeight = pageSize;
		image->internalFormat = deep ? GL_RGB8 : GL_RGB5_A1;
		glGetTexLevelParameteriv( GL_TEXTURE_2D, 0, GL_TEXTURE_RED_SIZE, &bits );

		bakedImages[p] = image;
	}
	Worker_Destroy( worker );
	numBaked = numPages;
	statStart = tr.frameCount + 1;		// making them counts as using them
	for ( i = 0, baked = 0 ; i < kept ; i++ ) {
		R_UseArea( &areas[i], R_BakedShader( areas[i].surf->shader, bakedImages[areas[i].page], areas[i].page ) );
		worldBaked += areas[i].world;
		baked++;
	}
	GL_CheckErrors();

	for ( i = 0 ; i < numSources ; i++ ) {
		free( sources[i].data );
	}
	free( sources );
	free( areas );
	free( pages[0] );
	free( pages[1] );
	free( packed );
	free( job.map );
	free( job.filled );
	sources = NULL;
	numSources = maxSources = 0;

	ri.Printf( PRINT_ALL, "...baked the light into %d of %d surfaces, %d don't fit, %d are too complex, %d have odd coordinates\n",
		baked, want + skipped[0] + skipped[1], want - kept, skipped[0], skipped[1] );
	ri.Printf( PRINT_ALL, "...that's %.0f%% of the size of the suitable ones, all of them would take %.0f MB\n",
		worldAll ? 100 * worldBaked / worldAll : 0, needed * pageBytes / ( (double)pageSize * pageSize * 1024 * 1024 ) );
	ri.Printf( PRINT_ALL, "...%d have less detail, on average they all have %.0f%%\n",
		reduced, worldBaked ? 100 * detailAll / worldBaked : 0 );
	ri.Printf( PRINT_ALL, "...using %d textures of %dx%d, %d bits for each colour, %.0f MB, in %.1f + %.1f seconds\n", numPages,
		pageSize, pageSize, (int)bits, numPages * (float)pageBytes / ( 1024 * 1024 ), ( prepared - start ) * 0.001f, ( ri.Milliseconds() - prepared ) * 0.001f );
}
#endif
