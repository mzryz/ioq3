/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// tr_lists.c -- keeps the parts of the map that never change in display lists
//
// Normally every visible surface is copied into tess and sent to OpenGL again
// each frame, once for each shader stage.  Flat surfaces and triangle meshes
// whose shader only needs a constant colour and plain texture coordinates can
// be stored once instead.  Each has two lists: one with the coordinates of its
// texture, and one with those of its lightmap.
//
// Surfaces that are lit by a dynamic light, in fog, or have any other kind of
// shader are drawn as before.  Curves are too, as their detail level changes.

#include "tr_local.h"

#ifdef USE_NATIVE_X11

#define LIST_TEXTURE	0
#define LIST_LIGHTMAP	1
#define LISTS_PER_SURF	2

#define MAX_BATCH		1024

static GLuint	firstList;
static int		numLists;

static GLuint	batch[MAX_BATCH];		// LIST_TEXTURE of each surface
static int		batchCount;
static int		batchVerts, batchIndexes;

// for working out how much this helps
static double	statStatic, statDynamic;

/*
================
R_StageIsStatic
================
*/
static qboolean R_StageIsStatic( const shaderStage_t *stage ) {
	const textureBundle_t *bundle = &stage->bundle[0];

	if ( stage->bundle[1].image[0] || bundle->numTexMods ) {
		return qfalse;
	}
	if ( bundle->tcGen != TCGEN_TEXTURE && bundle->tcGen != TCGEN_LIGHTMAP ) {
		return qfalse;
	}

	switch ( stage->rgbGen ) {
	case CGEN_IDENTITY:
	case CGEN_IDENTITY_LIGHTING:
	case CGEN_CONST:
	case CGEN_WAVEFORM:
		break;
	default:
		return qfalse;
	}

	switch ( stage->alphaGen ) {
	case AGEN_SKIP:
		// a waveform sets the alpha as well, and so do the others
	case AGEN_IDENTITY:
	case AGEN_CONST:
	case AGEN_WAVEFORM:
		return qtrue;
	default:
		return qfalse;
	}
}

/*
================
R_ShaderIsStatic
================
*/
static qboolean R_ShaderIsStatic( shader_t *shader ) {
	int i;

	if ( !shader->staticState ) {
		shader->staticState = 1;

		if ( shader->isSky || shader->numDeforms || shader->polygonOffset || shader->entityMergable
			|| shader->optimalStageIteratorFunc != RB_StageIteratorGeneric
			|| shader->sort < SS_OPAQUE || shader->sort > SS_SEE_THROUGH || !shader->stages[0] ) {
			shader->staticState = 2;
		}
		for ( i = 0; i < MAX_SHADER_STAGES && shader->stages[i]; i++ ) {
			if ( !R_StageIsStatic( shader->stages[i] ) ) {
				shader->staticState = 2;
			}
		}
	}

	return shader->staticState == 1;
}

/*
================
RB_BeginStaticSurfaces

Called for each batch, decides whether its surfaces may come from lists
================
*/
void RB_BeginStaticSurfaces( void ) {
	batchCount = batchVerts = batchIndexes = 0;
	tess.useLists = numLists && r_worldLists->integer && !tess.fogNum
		&& !r_showtris->integer && !r_shownormals->integer && !r_lightmap->integer
		&& R_ShaderIsStatic( tess.shader );
}

/*
================
RB_DrawStaticSurfaces
================
*/
void RB_DrawStaticSurfaces( void ) {
	int i, stage;

	if ( !batchCount ) {
		return;
	}

	GL_Cull( tess.shader->cullType );

	for ( stage = 0; stage < MAX_SHADER_STAGES && tess.xstages[stage]; stage++ ) {
		shaderStage_t	*pStage = tess.xstages[stage];
		byte			color[4];

		RB_ConstantStageColor( pStage, color );
		qglColor4ubv( color );
		R_BindAnimatedImage( &pStage->bundle[0] );
		GL_State( pStage->stateBits );

		glListBase( pStage->bundle[0].tcGen == TCGEN_LIGHTMAP ? LIST_LIGHTMAP : LIST_TEXTURE );
		glCallLists( batchCount, GL_UNSIGNED_INT, batch );
	}
	glListBase( 0 );

	backEnd.pc.c_shaders++;
	backEnd.pc.c_vertexes += batchVerts;
	backEnd.pc.c_indexes += batchIndexes;
	backEnd.pc.c_totalIndexes += batchIndexes * tess.numPasses;
	for ( i = 0; i < batchCount; i++ ) {
		statStatic++;
	}

	batchCount = batchVerts = batchIndexes = 0;
}

/*
================
RB_StaticSurface

Returns qfalse if the surface has to be drawn the normal way
================
*/
qboolean RB_StaticSurface( int list, int dlightBits, int numVerts, int numIndexes ) {
	if ( !tess.useLists || !list || ( dlightBits && backEnd.refdef.num_dlights ) ) {
		statDynamic++;
		return qfalse;
	}

	if ( batchCount == MAX_BATCH ) {
		RB_DrawStaticSurfaces();
	}
	batch[ batchCount++ ] = list;
	batchVerts += numVerts;
	batchIndexes += numIndexes;
	return qtrue;
}

typedef struct {
	const byte	*xyz, *st;
	int			stride;
} listVerts_t;

static void R_ListVertex( const listVerts_t *v, int index ) {
	qglTexCoord2fv( (const float *)( v->st + index * v->stride ) );
	qglVertex3fv( (const float *)( v->xyz + index * v->stride ) );
}

/*
================
R_ListTriangles

Sends the triangles in their original order, joined into strips where possible
================
*/
static void R_ListTriangles( const listVerts_t *v, const int *indexes, int numIndexes ) {
	int			i, r, a = -1, b = -1;		// the edge that the next one has to share
	qboolean	open = qfalse, even = qfalse;

	for ( i = 0; i + 2 < numIndexes; i += 3 ) {
		const int *t = indexes + i;

		if ( open ) {
			for ( r = 0; r < 3; r++ ) {
				int p = t[r], q = t[( r + 1 ) % 3];

				// the winding alternates along a strip
				if ( even ? ( p == a && q == b ) : ( p == b && q == a ) ) {
					break;
				}
			}
			if ( r < 3 ) {
				a = b;
				b = t[( r + 2 ) % 3];
				R_ListVertex( v, b );
				even = !even;
				continue;
			}
			qglEnd();
		}

		qglBegin( GL_TRIANGLE_STRIP );
		R_ListVertex( v, t[0] );
		R_ListVertex( v, t[1] );
		R_ListVertex( v, t[2] );
		a = t[1];
		b = t[2];
		open = qtrue;
		even = qfalse;
	}

	if ( open ) {
		qglEnd();
	}
}

/*
================
R_FreeWorldLists
================
*/
void R_FreeWorldLists( void ) {
	if ( numLists ) {
		glDeleteLists( firstList, numLists );
		if ( statStatic + statDynamic > 0 ) {
			ri.Printf( PRINT_ALL, "World lists: %.0f%% of flat and mesh surfaces drawn from lists\n",
				100 * statStatic / ( statStatic + statDynamic ) );
		}
	}
	numLists = 0;
	statStatic = statDynamic = 0;
}

/*
================
R_BuildWorldLists
================
*/
void R_BuildWorldLists( world_t *world ) {
	int i, j, count = 0, next;

	R_IssuePendingRenderCommands();
	R_FreeWorldLists();
	if ( !r_worldLists->integer ) {
		return;
	}

	for ( i = 0; i < world->numsurfaces; i++ ) {
		surfaceType_t type = *world->surfaces[i].data;

		if ( ( type == SF_FACE || type == SF_TRIANGLES ) && R_ShaderIsStatic( world->surfaces[i].shader ) ) {
			count++;
		}
	}
	if ( !count ) {
		return;
	}
	firstList = glGenLists( count * LISTS_PER_SURF );
	if ( !firstList ) {
		ri.Printf( PRINT_WARNING, "WARNING: no display lists for the world\n" );
		return;
	}
	numLists = count * LISTS_PER_SURF;

	next = firstList;
	for ( i = 0; i < world->numsurfaces; i++ ) {
		surfaceType_t	*data = world->surfaces[i].data;
		listVerts_t		verts[LISTS_PER_SURF];
		const int		*indexes;
		int				numIndexes;

		if ( ( *data != SF_FACE && *data != SF_TRIANGLES ) || !R_ShaderIsStatic( world->surfaces[i].shader ) ) {
			continue;
		}

		if ( *data == SF_FACE ) {
			srfSurfaceFace_t *face = (srfSurfaceFace_t *)data;

			face->list = next;
			verts[LIST_TEXTURE].xyz = (const byte *)&face->points[0][0];
			verts[LIST_TEXTURE].stride = sizeof( face->points[0] );
			verts[LIST_LIGHTMAP] = verts[LIST_TEXTURE];
			verts[LIST_TEXTURE].st = (const byte *)&face->points[0][3];
			verts[LIST_LIGHTMAP].st = (const byte *)&face->points[0][5];
			indexes = (const int *)( (const byte *)face + face->ofsIndices );
			numIndexes = face->numIndices;
		} else {
			srfTriangles_t *tri = (srfTriangles_t *)data;

			tri->list = next;
			verts[LIST_TEXTURE].xyz = (const byte *)tri->verts[0].xyz;
			verts[LIST_TEXTURE].stride = sizeof( tri->verts[0] );
			verts[LIST_LIGHTMAP] = verts[LIST_TEXTURE];
			verts[LIST_TEXTURE].st = (const byte *)tri->verts[0].st;
			verts[LIST_LIGHTMAP].st = (const byte *)tri->verts[0].lightmap;
			indexes = tri->indexes;
			numIndexes = tri->numIndexes;
		}

		for ( j = 0; j < LISTS_PER_SURF; j++ ) {
			glNewList( next++, GL_COMPILE );
			R_ListTriangles( &verts[j], indexes, numIndexes );
			glEndList();
		}
	}

	ri.Printf( PRINT_ALL, "World lists: %d of %d surfaces\n", count, world->numsurfaces );
}

#endif
