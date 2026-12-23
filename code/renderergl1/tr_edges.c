/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// tr_edges.c -- hides the jagged edges of walls under smooth lines
//
// Lines can be anti-aliased by graphics cards that have no other way to do it.
// Once all solid surfaces are drawn, the edges of the walls are drawn again as
// smooth lines with the wall's own texture, which blends the wall into whatever
// is behind it.
//
// This needs walls with the light in their textures already, see tr_bake.c, as
// one line is enough for those.  Edges between surfaces that continue each other
// are left out, and so are the inside corners of rooms if r_smoothEdges is 1.

#include "tr_local.h"

#ifdef USE_NATIVE_X11

#define EDGE_HASH		16384
#define EDGE_GRID		8			// corners closer than about 1/8 unit are the same
#define MAX_EDGE_VERTS	24576		// in one view
#define MAX_EDGE_RUNS	2048
#define EDGE_NEARER		0.998f		// keeps the lines in front of their own walls

#ifndef GL_TEXTURE_LOD_BIAS_S_SGIX
#define GL_TEXTURE_LOD_BIAS_S_SGIX		0x818E
#define GL_TEXTURE_LOD_BIAS_T_SGIX		0x818F
#endif
#ifndef GL_TEXTURE_FILTER_CONTROL_EXT
#define GL_TEXTURE_FILTER_CONTROL_EXT	0x8500
#define GL_TEXTURE_LOD_BIAS_EXT			0x8501
#endif

typedef struct {
	float	xyz[3];
	float	st[2];
	byte	color[4];
} edgeVert_t;

struct surfaceEdges_s {
	image_t		*image;
	int			numVerts;
	edgeVert_t	verts[1];			// variable sized, two for each edge
};

typedef struct {
	image_t	*image;
	int		first, count;
} edgeRun_t;

// for finding out which edges there are
typedef struct {
	int		next;					// with the same hash
	int		surf;
	int		key[6];
	int		a, b;					// vertexes of the surface
	vec3_t	start, normal, apex;	// the triangle's other corner
} edge_t;

typedef struct {
	const byte	*xyz, *normal;		// no normal if it's the same everywhere
	const byte	*st, *color;
	vec3_t		flat;
	int			stride;
	int			numIndexes;
	const int	*indexes;
	surfaceEdges_t **edges;
} edgeMesh_t;

static edgeVert_t	edgeVerts[MAX_EDGE_VERTS];
static edgeRun_t	edgeRuns[MAX_EDGE_RUNS];
static int			numEdgeVerts, numEdgeRuns;

static double		statViews, statEdges, statDropped;

/*
================
R_GetEdgeMesh
================
*/
static qboolean R_GetEdgeMesh( const msurface_t *surf, edgeMesh_t *mesh ) {
	if ( *surf->data == SF_FACE ) {
		srfSurfaceFace_t *face = (srfSurfaceFace_t *)surf->data;

		mesh->xyz = (const byte *)&face->points[0][0];
		mesh->st = (const byte *)&face->points[0][3];
		mesh->color = (const byte *)&face->points[0][7];
		mesh->normal = NULL;
		VectorCopy( face->plane.normal, mesh->flat );
		mesh->stride = sizeof( face->points[0] );
		mesh->numIndexes = face->numIndices;
		mesh->indexes = (const int *)( (const byte *)face + face->ofsIndices );
		mesh->edges = &face->edges;
		return qtrue;
	}
	if ( *surf->data == SF_TRIANGLES ) {
		srfTriangles_t *tri = (srfTriangles_t *)surf->data;

		mesh->xyz = (const byte *)tri->verts[0].xyz;
		mesh->st = (const byte *)tri->verts[0].st;
		mesh->color = (const byte *)tri->verts[0].color;
		mesh->normal = (const byte *)tri->verts[0].normal;
		mesh->stride = sizeof( tri->verts[0] );
		mesh->numIndexes = tri->numIndexes;
		mesh->indexes = tri->indexes;
		mesh->edges = &tri->edges;
		return qtrue;
	}
	return qfalse;
}

/*
================
R_WantsSmoothEdges
================
*/
static qboolean R_WantsSmoothEdges( const shader_t *shader ) {
	const shaderStage_t *stage = shader->stages[0];

	return stage && !shader->stages[1] && shader->sort == SS_OPAQUE
		&& !Q_strncmp( shader->name, "*baked", 6 ) && stage->bundle[0].image[0];
}

/*
================
R_AddEdge
================
*/
static void R_AddEdge( edge_t *edge, int *hashes, edge_t *edges, const edgeMesh_t *mesh, int surf,
		int a, int b, int c ) {
	const float	*p = (const float *)( mesh->xyz + a * mesh->stride );
	const float	*q = (const float *)( mesh->xyz + b * mesh->stride );
	const float	*r = (const float *)( mesh->xyz + c * mesh->stride );
	const float	*up = mesh->normal ? (const float *)( mesh->normal + a * mesh->stride ) : mesh->flat;
	vec3_t		u, v;
	int			i, from[3], to[3], order = 0;
	unsigned	hash = 0;

	edge->surf = surf;
	edge->a = a;
	edge->b = b;
	VectorCopy( p, edge->start );
	VectorCopy( r, edge->apex );
	VectorSubtract( q, p, u );
	VectorSubtract( r, p, v );
	CrossProduct( u, v, edge->normal );
	VectorNormalize( edge->normal );
	if ( DotProduct( edge->normal, up ) < 0 ) {
		VectorNegate( edge->normal, edge->normal );
	}

	// the same from both sides
	for ( i = 0 ; i < 3 ; i++ ) {
		from[i] = (int)floor( p[i] * EDGE_GRID + 0.5 );
		to[i] = (int)floor( q[i] * EDGE_GRID + 0.5 );
		if ( !order ) {
			order = from[i] - to[i];
		}
	}
	for ( i = 0 ; i < 3 ; i++ ) {
		edge->key[i] = order < 0 ? from[i] : to[i];
		edge->key[i + 3] = order < 0 ? to[i] : from[i];
	}
	for ( i = 0 ; i < 6 ; i++ ) {
		hash = hash * 31 + (unsigned)edge->key[i];
	}
	hash = ( hash ^ ( hash >> 14 ) ) & ( EDGE_HASH - 1 );
	edge->next = hashes[hash];
	hashes[hash] = edge - edges;
}

/*
================
R_EdgeShows

Whether there is anything to smooth: not if another surface goes on in the same
direction, and usually not in an inside corner.
================
*/
static qboolean R_EdgeShows( const edge_t *edge, const edge_t *edges, int first ) {
	int i;

	for ( i = first ; i >= 0 ; i = edges[i].next ) {
		const edge_t	*other = &edges[i];
		vec3_t			d;

		if ( other == edge || memcmp( other->key, edge->key, sizeof( edge->key ) ) ) {
			continue;
		}
		if ( DotProduct( other->normal, edge->normal ) > 0.999f ) {
			return qfalse;
		}
		VectorSubtract( other->apex, edge->start, d );
		if ( r_smoothEdges->integer < 2 && DotProduct( d, edge->normal ) > 0.1f ) {
			return qfalse;
		}
	}
	return qtrue;
}

/*
================
R_BuildEdges
================
*/
void R_BuildEdges( world_t *world ) {
	msurface_t	*surfs = world->bmodels[0].firstSurface;	// doors and the like move
	int			numSurfs = world->bmodels[0].numSurfaces;
	int			i, j, k, count = 0, next = 0, shown = 0, walls = 0, start = ri.Milliseconds();
	int			*hashes, *heads;
	edge_t		*edges;
	edgeMesh_t	mesh;

	numEdgeVerts = numEdgeRuns = 0;
	statViews = statEdges = statDropped = 0;
	if ( !r_smoothEdges->integer ) {
		return;
	}

	for ( i = 0 ; i < numSurfs ; i++ ) {
		if ( surfs[i].shader->sort == SS_OPAQUE && !surfs[i].shader->isSky && R_GetEdgeMesh( &surfs[i], &mesh ) ) {
			count += mesh.numIndexes / 3 * 3;
			walls += R_WantsSmoothEdges( surfs[i].shader );
		}
	}
	if ( !walls ) {
		ri.Printf( PRINT_ALL, "Smooth edges: none, they need pre-lit walls (r_bakeLight 1)\n" );
		return;
	}

	edges = ri.Hunk_AllocateTempMemory( count * sizeof( *edges ) );
	hashes = ri.Hunk_AllocateTempMemory( EDGE_HASH * sizeof( *hashes ) );
	heads = ri.Hunk_AllocateTempMemory( count * sizeof( *heads ) );
	for ( i = 0 ; i < EDGE_HASH ; i++ ) {
		hashes[i] = -1;
	}

	for ( i = 0 ; i < numSurfs ; i++ ) {
		if ( surfs[i].shader->sort != SS_OPAQUE || surfs[i].shader->isSky || !R_GetEdgeMesh( &surfs[i], &mesh ) ) {
			continue;
		}
		for ( j = 0 ; j + 2 < mesh.numIndexes ; j += 3 ) {
			const int *t = mesh.indexes + j;

			for ( k = 0 ; k < 3 ; k++ ) {
				R_AddEdge( &edges[next], hashes, edges, &mesh, i, t[k], t[( k + 1 ) % 3], t[( k + 2 ) % 3] );
				next++;
			}
		}
	}

	// where to start looking for the others
	for ( i = 0 ; i < EDGE_HASH ; i++ ) {
		for ( j = hashes[i] ; j >= 0 ; j = edges[j].next ) {
			heads[j] = hashes[i];
		}
	}

	// they are in the order of the surfaces
	for ( i = 0 ; i < next ; i = j ) {
		int				surf = edges[i].surf, used = 0;
		surfaceEdges_t	*out;

		for ( j = i ; j < next && edges[j].surf == surf ; j++ ) {
			if ( R_WantsSmoothEdges( surfs[surf].shader ) && R_EdgeShows( &edges[j], edges, heads[j] ) ) {
				used++;
			} else {
				edges[j].a = -1;
			}
		}
		if ( !used ) {
			continue;
		}

		R_GetEdgeMesh( &surfs[surf], &mesh );
		out = ri.Hunk_Alloc( sizeof( *out ) + ( used * 2 - 1 ) * sizeof( out->verts[0] ), h_low );
		out->image = surfs[surf].shader->stages[0]->bundle[0].image[0];
		out->numVerts = 0;
		for ( k = i ; k < j ; k++ ) {
			int end;

			for ( end = 0 ; end < 2 && edges[k].a >= 0 ; end++ ) {
				edgeVert_t	*v = &out->verts[out->numVerts++];
				int			index = ( end ? edges[k].b : edges[k].a ) * mesh.stride;

				Com_Memcpy( v->xyz, mesh.xyz + index, sizeof( v->xyz ) );
				Com_Memcpy( v->st, mesh.st + index, sizeof( v->st ) );
				Com_Memcpy( v->color, mesh.color + index, sizeof( v->color ) );
				v->color[3] = 255;
			}
		}
		*mesh.edges = out;
		shown += used;
	}

	ri.Hunk_FreeTempMemory( heads );
	ri.Hunk_FreeTempMemory( hashes );
	ri.Hunk_FreeTempMemory( edges );

	ri.Printf( PRINT_ALL, "Smooth edges: %d of %d on %d walls, found in %d ms\n",
		shown, next, walls, ri.Milliseconds() - start );
}

/*
================
R_FreeEdges
================
*/
void R_FreeEdges( void ) {
	if ( statViews > 0 ) {
		ri.Printf( PRINT_ALL, "Smooth edges: %.0f in each view, %.0f too many\n",
			statEdges / statViews, statDropped / statViews );
	}
	numEdgeVerts = numEdgeRuns = 0;
	statViews = statEdges = statDropped = 0;
}

/*
================
RB_AddEdges

Called for each surface that is drawn, remembers its edges for later
================
*/
void RB_AddEdges( const surfaceEdges_t *edges, int dlightBits ) {
	edgeRun_t *run;

	// lines wouldn't have the light or the fog on them
	if ( dlightBits || tess.fogNum || backEnd.currentEntity != &tr.worldEntity ) {
		return;
	}
	if ( numEdgeVerts + edges->numVerts > MAX_EDGE_VERTS || numEdgeRuns == MAX_EDGE_RUNS ) {
		statDropped += edges->numVerts / 2;
		return;
	}

	run = numEdgeRuns ? &edgeRuns[numEdgeRuns - 1] : NULL;
	if ( !run || run->image != edges->image ) {
		run = &edgeRuns[numEdgeRuns++];
		run->image = edges->image;
		run->first = numEdgeVerts;
		run->count = 0;
	}
	Com_Memcpy( &edgeVerts[numEdgeVerts], edges->verts, edges->numVerts * sizeof( edgeVerts[0] ) );
	numEdgeVerts += edges->numVerts;
	run->count += edges->numVerts;
}

/*
================
RB_BlurEdges

A line only shows how fast the texture goes by along it, not across it.  On a floor
that is seen from a low angle that would give a far too sharp version of the texture,
and specks along the edge.
================
*/
static void RB_BlurEdges( float bias, qboolean image ) {
	static int	support = -1;		// 1 = for everything, 2 = for each texture

	if ( support < 0 ) {
		support = strstr( glConfig.extensions_string, "GL_EXT_texture_lod_bias" ) ? 1
			: strstr( glConfig.extensions_string, "GL_SGIX_texture_lod_bias" ) ? 2 : 0;
	}
	if ( support == 1 && !image ) {
		glTexEnvf( GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, bias );
	} else if ( support == 2 && image ) {
		qglTexParameterf( GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS_S_SGIX, bias );
		qglTexParameterf( GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS_T_SGIX, bias );
	}
}

/*
================
RB_DrawEdges

Called when all solid surfaces of the view are there
================
*/
void RB_DrawEdges( qboolean depthHack ) {
	float	matrix[16];
	int		i;

	if ( !numEdgeRuns ) {
		return;
	}
	if ( r_smoothEdgeWidth->value <= 0 ) {
		numEdgeVerts = numEdgeRuns = 0;
		return;
	}
	statViews++;
	statEdges += numEdgeVerts / 2;

	// moving everything towards the eye changes the depth, but not where it is on the screen
	for ( i = 0 ; i < 16 ; i++ ) {
		matrix[i] = backEnd.viewParms.world.modelMatrix[i] * ( ( i & 3 ) == 3 ? 1.0f : EDGE_NEARER );
	}
	qglLoadMatrixf( matrix );
	if ( depthHack ) {
		qglDepthRange( 0, 1 );
	}

	GL_State( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA );
	qglEnable( GL_LINE_SMOOTH );
	glLineWidth( r_smoothEdgeWidth->value );

	qglEnableClientState( GL_COLOR_ARRAY );
	qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
	qglVertexPointer( 3, GL_FLOAT, sizeof( edgeVert_t ), edgeVerts[0].xyz );
	qglTexCoordPointer( 2, GL_FLOAT, sizeof( edgeVert_t ), edgeVerts[0].st );
	qglColorPointer( 4, GL_UNSIGNED_BYTE, sizeof( edgeVert_t ), edgeVerts[0].color );
	RB_BlurEdges( r_smoothEdgeBlur->value, qfalse );
	for ( i = 0 ; i < numEdgeRuns ; i++ ) {
		GL_Bind( edgeRuns[i].image );
		RB_BlurEdges( r_smoothEdgeBlur->value, qtrue );
		glDrawArrays( GL_LINES, edgeRuns[i].first, edgeRuns[i].count );
		RB_BlurEdges( 0, qtrue );
	}
	RB_BlurEdges( 0, qfalse );

	glLineWidth( 1 );
	qglDisable( GL_LINE_SMOOTH );
	if ( depthHack ) {
		qglDepthRange( 0, 0.3 );
	}
	qglLoadMatrixf( backEnd.or.modelMatrix );
	numEdgeVerts = numEdgeRuns = 0;
}

#endif
