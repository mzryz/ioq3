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
//
// Curves get lines around their rims, and where they turn away from the viewer.
// That's different in each frame, so it is found while drawing.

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

enum { RIM_TOP, RIM_BOTTOM, RIM_LEFT, RIM_RIGHT, NUM_RIMS };

struct curveEdges_s {
	image_t		*image;
	qboolean	twoSided;
	qboolean	joined[NUM_RIMS];	// another curve goes on smoothly there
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

static double		statViews, statEdges, statCurves, statDropped;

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
R_RimVert

The vertexes along one side of a curve
================
*/
static const drawVert_t *R_RimVert( const srfGridMesh_t *grid, int rim, int i ) {
	switch ( rim ) {
	case RIM_TOP:
		return &grid->verts[i];
	case RIM_BOTTOM:
		return &grid->verts[( grid->height - 1 ) * grid->width + i];
	case RIM_LEFT:
		return &grid->verts[i * grid->width];
	default:
		return &grid->verts[i * grid->width + grid->width - 1];
	}
}

static int R_RimLength( const srfGridMesh_t *grid, int rim ) {
	return rim == RIM_TOP || rim == RIM_BOTTOM ? grid->width : grid->height;
}

static qboolean R_SamePlace( const drawVert_t *a, const drawVert_t *b ) {
	return fabs( a->xyz[0] - b->xyz[0] ) < 0.1f && fabs( a->xyz[1] - b->xyz[1] ) < 0.1f
		&& fabs( a->xyz[2] - b->xyz[2] ) < 0.1f;
}

/*
================
R_RimsJoin

Whether two curves have a side in common, and go on in the same direction there
================
*/
static qboolean R_RimsJoin( const srfGridMesh_t *a, int rimA, const srfGridMesh_t *b, int rimB ) {
	int					lengthA = R_RimLength( a, rimA ), lengthB = R_RimLength( b, rimB ), i;
	const drawVert_t	*start = R_RimVert( a, rimA, 0 ), *end = R_RimVert( a, rimA, lengthA - 1 );
	const drawVert_t	*first = R_RimVert( b, rimB, 0 ), *last = R_RimVert( b, rimB, lengthB - 1 );
	const drawVert_t	*middle;

	if ( R_SamePlace( start, last ) && R_SamePlace( end, first ) ) {
		const drawVert_t *swap = first;

		first = last;
		last = swap;
	} else if ( !R_SamePlace( start, first ) || !R_SamePlace( end, last ) ) {
		return qfalse;
	}
	if ( DotProduct( start->normal, first->normal ) < 0.9f || DotProduct( end->normal, last->normal ) < 0.9f ) {
		return qfalse;
	}

	// not another way between the same two points
	middle = R_RimVert( a, rimA, lengthA / 2 );
	for ( i = 0 ; i < lengthB ; i++ ) {
		if ( Distance( middle->xyz, R_RimVert( b, rimB, i )->xyz ) < 1 ) {
			return qtrue;
		}
	}
	return lengthA != lengthB;
}

/*
================
R_BuildCurveEdges
================
*/
static void R_BuildCurveEdges( msurface_t *surfs, int numSurfs ) {
	srfGridMesh_t	**grids;
	int				i, j, k, l, numGrids = 0, joins = 0, start = ri.Milliseconds();

	grids = ri.Hunk_AllocateTempMemory( ( numSurfs + 1 ) * sizeof( *grids ) );
	for ( i = 0 ; i < numSurfs ; i++ ) {
		srfGridMesh_t *grid = (srfGridMesh_t *)surfs[i].data;

		if ( *surfs[i].data != SF_GRID || !R_WantsSmoothEdges( surfs[i].shader ) ) {
			continue;
		}
		grid->edges = ri.Hunk_Alloc( sizeof( *grid->edges ), h_low );
		grid->edges->image = surfs[i].shader->stages[0]->bundle[0].image[0];
		grid->edges->twoSided = surfs[i].shader->cullType == CT_TWO_SIDED;
		grids[numGrids++] = grid;
	}

	for ( i = 0 ; i < numGrids ; i++ ) {
		for ( j = i ; j < numGrids ; j++ ) {
			// most of them are nowhere near
			for ( k = 0 ; k < 3 ; k++ ) {
				if ( grids[i]->meshBounds[0][k] > grids[j]->meshBounds[1][k] + 1
					|| grids[j]->meshBounds[0][k] > grids[i]->meshBounds[1][k] + 1 ) {
					break;
				}
			}
			if ( k < 3 ) {
				continue;
			}
			for ( k = 0 ; k < NUM_RIMS ; k++ ) {
				for ( l = 0 ; l < NUM_RIMS ; l++ ) {
					if ( ( i != j || k < l ) && R_RimsJoin( grids[i], k, grids[j], l ) ) {
						grids[i]->edges->joined[k] = qtrue;
						grids[j]->edges->joined[l] = qtrue;
						joins++;
					}
				}
			}
		}
	}
	ri.Hunk_FreeTempMemory( grids );

	if ( numGrids ) {
		ri.Printf( PRINT_ALL, "Smooth curves: %d, joined in %d places, found in %d ms\n",
			numGrids, joins, ri.Milliseconds() - start );
	}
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
	statViews = statEdges = statCurves = statDropped = 0;
	if ( !r_smoothEdges->integer ) {
		return;
	}
	R_BuildCurveEdges( surfs, numSurfs );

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
		ri.Printf( PRINT_ALL, "Smooth edges: %.0f in each view, %.0f of them on curves, %.0f too many\n",
			statEdges / statViews, statCurves / statViews, statDropped / statViews );
	}
	numEdgeVerts = numEdgeRuns = 0;
	statViews = statEdges = statCurves = statDropped = 0;
}

/*
================
RB_EdgeRun

The lines with this texture, there has to be room for another
================
*/
static edgeRun_t *RB_EdgeRun( image_t *image ) {
	edgeRun_t *run = numEdgeRuns ? &edgeRuns[numEdgeRuns - 1] : NULL;

	if ( !run || run->image != image ) {
		run = &edgeRuns[numEdgeRuns++];
		run->image = image;
		run->first = numEdgeVerts;
		run->count = 0;
	}
	return run;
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

	run = RB_EdgeRun( edges->image );
	Com_Memcpy( &edgeVerts[numEdgeVerts], edges->verts, edges->numVerts * sizeof( edgeVerts[0] ) );
	numEdgeVerts += edges->numVerts;
	run->count += edges->numVerts;
}

/*
================
RB_AddCurveLine
================
*/
static void RB_AddCurveLine( edgeRun_t *run, const drawVert_t *a, const drawVert_t *b ) {
	edgeVert_t	*out = &edgeVerts[numEdgeVerts];
	int			i;

	if ( numEdgeVerts + 2 > MAX_EDGE_VERTS ) {
		statDropped++;
		return;
	}
	for ( i = 0 ; i < 2 ; i++, out++, a = b ) {
		VectorCopy( a->xyz, out->xyz );
		out->st[0] = a->st[0];
		out->st[1] = a->st[1];
		Com_Memcpy( out->color, a->color, sizeof( out->color ) );
		out->color[3] = 255;
	}
	numEdgeVerts += 2;
	run->count += 2;
	statCurves++;
}

/*
================
RB_CurveFacing

1 if the front of a triangle is towards the viewer, -1 if it's the back, and 0 if there
is no triangle.  *steep is set if it is seen from the side, or nearly.
================
*/
static int RB_CurveFacing( const drawVert_t *a, const drawVert_t *b, const drawVert_t *c, qboolean *steep ) {
	vec3_t	u, v, normal, eye;
	float	d, size;

	VectorSubtract( b->xyz, a->xyz, u );
	VectorSubtract( c->xyz, a->xyz, v );
	CrossProduct( v, u, normal );		// front sides are clockwise
	size = DotProduct( normal, normal );
	if ( size < 0.001f ) {
		return 0;
	}
	VectorSubtract( backEnd.viewParms.or.origin, a->xyz, eye );
	d = DotProduct( normal, eye );
	*steep = d * d < 0.16f * size * DotProduct( eye, eye );
	return d > 0 ? 1 : -1;
}

/*
================
RB_AddCurveEdges

Called for each curve that is drawn, with the rows and columns that are used at this
distance.  Each square has two triangles, divided from its bottom left to its top right
like in RB_SurfaceGrid.
================
*/
void RB_AddCurveEdges( const srfGridMesh_t *grid, const int *columns, int numColumns,
		const int *rows, int numRows, int dlightBits ) {
	const curveEdges_t	*edges = grid->edges;
	int					above[MAX_GRID_SIZE];
	edgeRun_t			*run;
	int					i, j;

	if ( !r_smoothCurves->integer || dlightBits || tess.fogNum || backEnd.currentEntity != &tr.worldEntity ) {
		return;
	}
	if ( numEdgeRuns == MAX_EDGE_RUNS ) {
		statDropped++;
		return;
	}
	run = RB_EdgeRun( edges->image );

#define SHOWS( facing )		( ( facing ) > 0 || ( edges->twoSided && ( facing ) ) )
#define TURNS( one, other )	( ( one ) * ( other ) < 0 )

	for ( i = 0 ; i < numRows - 1 ; i++ ) {
		const drawVert_t	*top = grid->verts + rows[i] * grid->width;
		const drawVert_t	*bottom = grid->verts + rows[i + 1] * grid->width;
		int					left = 0;

		for ( j = 0 ; j < numColumns - 1 ; j++ ) {
			const drawVert_t	*a = top + columns[j], *b = top + columns[j + 1];
			const drawVert_t	*c = bottom + columns[j], *d = bottom + columns[j + 1];
			qboolean			steep[2] = { qfalse, qfalse };
			int					first = RB_CurveFacing( a, c, b, &steep[0] );
			int					second = RB_CurveFacing( b, c, d, &steep[1] );

			if ( TURNS( first, second ) ) {
				RB_AddCurveLine( run, c, b );
			}
			// where one triangle has no size, the other one is next to the neighbour
			if ( !first ) {
				first = second;
				steep[0] = steep[1];
			} else if ( !second ) {
				second = first;
				steep[1] = steep[0];
			}

			if ( i ? TURNS( above[j], first ) : SHOWS( first ) && ( steep[0] || !edges->joined[RIM_TOP] ) ) {
				RB_AddCurveLine( run, a, b );
			}
			if ( j ? TURNS( left, first ) : SHOWS( first ) && ( steep[0] || !edges->joined[RIM_LEFT] ) ) {
				RB_AddCurveLine( run, a, c );
			}
			if ( i == numRows - 2 && SHOWS( second ) && ( steep[1] || !edges->joined[RIM_BOTTOM] ) ) {
				RB_AddCurveLine( run, c, d );
			}
			if ( j == numColumns - 2 && SHOWS( second ) && ( steep[1] || !edges->joined[RIM_RIGHT] ) ) {
				RB_AddCurveLine( run, b, d );
			}
			above[j] = second;
			left = second;
		}
	}

#undef SHOWS
#undef TURNS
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
		if ( !edgeRuns[i].count ) {
			continue;		// a curve that didn't need any
		}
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
