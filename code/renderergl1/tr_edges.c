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
// That's different in each frame, so it is found while drawing.  So are the outlines
// of players, weapons and items, with the light that they have at the moment.

#include "tr_local.h"

#ifdef USE_NATIVE_X11

#define EDGE_HASH		16384
#define EDGE_GRID		8			// corners closer than about 1/8 unit are the same
#define MAX_EDGE_VERTS	24576		// in one view
#define MAX_EDGE_RUNS	2048
#define EDGE_NEARER		0.998f		// keeps the lines in front of their own walls
#define EDGE_INSET		0.5f		// where in the texture they are, in texels from the edge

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

// Two surfaces that meet both have a line there.  Only one of them is any good: beyond
// the edge the other surface can be nearer than the line, and that hides it.  Then the
// other line would draw over the good one.
typedef struct {
	enum {
		PAIR_NONE,			// always draw it
		PAIR_OUTSIDE,		// the one that faces the viewer the most
		PAIR_INSIDE,		// the one that's seen from the lowest angle
		PAIR_FLAT			// they are in one plane, the one on the viewer's side
	}			kind;
	qboolean	first;		// if it doesn't matter
	vec3_t		normal;		// or which way this one goes from the edge
	vec3_t		otherNormal;
} edgePair_t;

struct surfaceEdges_s {
	image_t		*image;
	qboolean	oneSided;			// and flat, so it only shows from in front of this
	vec3_t		normal;
	float		dist;
	edgePair_t	*pairs;				// one for each edge
	int			numVerts;
	edgeVert_t	verts[1];			// variable sized, two for each edge
};

enum { RIM_TOP, RIM_BOTTOM, RIM_LEFT, RIM_RIGHT, NUM_RIMS };

struct curveEdges_s {
	image_t		*image;
	qboolean	twoSided;
	qboolean	joined[NUM_RIMS];	// another curve goes on smoothly there
	qboolean	wrapsAcross, wrapsDown;	// the first and last side are the same place
};

typedef struct {
	image_t		*image;
	qboolean	depthHack;		// the weapon in the player's hands
	int			first, count;
} edgeRun_t;

// an edge of a model.  Where the texture has a seam its two triangles have vertexes
// of their own.
typedef struct {
	short	tris[2];			// the second one is -1 if there is nothing on that side
	short	verts[2][2];
} modelEdge_t;

typedef struct {
	int			numEdges;
	modelEdge_t	edges[1];		// variable sized
} modelEdges_t;

#define MAX_MODEL_EDGES	4096	// surfaces of models
#define MODEL_HASH		1024
#define MAX_NOTED		64

// for finding out which edges there are
typedef struct {
	int		next;					// with the same hash
	int		surf;
	int		key[6];
	int		a, b, c;				// vertexes of the surface, the last one is opposite the edge
	qboolean	shows;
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

static int			*surfOwners;	// which door or other moving part they belong to, 0 is the world

static edgeVert_t	edgeVerts[MAX_EDGE_VERTS];
static edgeRun_t	edgeRuns[MAX_EDGE_RUNS];
static int			numEdgeVerts, numEdgeRuns;

static modelEdges_t	*modelEdges[MAX_MODEL_EDGES];	// md3Surface_t's flags are the index, 0 for none
static int			numModelEdges = 1;
static int			modelMsec;

// the surfaces of models in this batch
static struct {
	const md3Surface_t	*surface;
	int					firstVert;
} noted[MAX_NOTED];
static int			numNoted;

static double		statViews, statEdges, statCurves, statModels, statDropped;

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
	edge->c = c;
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
R_EdgeSide

Which way a triangle goes from the edge that it shares with others
================
*/
static void R_EdgeSide( const edge_t *edge, vec3_t side ) {
	vec3_t	along;
	int		i;

	for ( i = 0 ; i < 3 ; i++ ) {
		along[i] = edge->key[i + 3] - edge->key[i];
	}
	VectorNormalize( along );
	VectorSubtract( edge->apex, edge->start, side );
	VectorMA( side, -DotProduct( side, along ), along, side );
}

/*
================
R_ColoursDiffer

For surfaces in one plane, whether it's visible where one ends
================
*/
static qboolean R_ColoursDiffer( const msurface_t *surfs, const edge_t *a, const edge_t *b ) {
	const msurface_t	*one = &surfs[a->surf], *two = &surfs[b->surf];

	return r_smoothEdges->integer > 1 && one != two && ( one->unlitShader ? one->unlitShader : one->shader )
		!= ( two->unlitShader ? two->unlitShader : two->shader );
}

/*
================
R_PairEdge

Finds the other surface with a line in the same place
================
*/
static void R_PairEdge( const msurface_t *surfs, const edge_t *edge, const edge_t *edges, int first, edgePair_t *pair ) {
	const edge_t	*found = NULL;
	int				i;

	Com_Memset( pair, 0, sizeof( *pair ) );
	for ( i = first ; i >= 0 ; i = edges[i].next ) {
		const edge_t *other = &edges[i];

		if ( other == edge || !other->shows || memcmp( other->key, edge->key, sizeof( edge->key ) )
			|| surfOwners[other->surf] != surfOwners[edge->surf] ) {
			continue;
		}
		if ( found ) {
			return;		// more than two
		}
		found = other;
	}
	if ( !found || surfs[found->surf].fogIndex || surfs[found->surf].shader->cullType != CT_FRONT_SIDED ) {
		return;			// that one isn't always drawn
	}
	pair->first = edge < found;
	if ( DotProduct( edge->normal, found->normal ) > 0.999f ) {
		pair->kind = PAIR_FLAT;
		R_EdgeSide( edge, pair->normal );
	} else {
		vec3_t otherSide;

		R_EdgeSide( found, otherSide );
		pair->kind = DotProduct( otherSide, edge->normal ) > 0 ? PAIR_INSIDE : PAIR_OUTSIDE;
		VectorCopy( edge->normal, pair->normal );
		VectorCopy( found->normal, pair->otherNormal );
	}
}

/*
================
R_EdgeShows

Whether there is anything to smooth: not if another surface goes on in the same
direction, and usually not in an inside corner.  Doors and such are often made of blocks
with hidden sides between them, and those can be black.
================
*/
static qboolean R_EdgeShows( const msurface_t *surfs, const edge_t *edge, const edge_t *edges, int first ) {
	vec3_t	side;
	int		i, j;

	R_EdgeSide( edge, side );
	for ( i = first ; i >= 0 ; i = edges[i].next ) {
		const edge_t	*other = &edges[i];
		vec3_t			otherSide;
		float			facing;

		if ( other == edge || memcmp( other->key, edge->key, sizeof( edge->key ) )
			|| surfOwners[other->surf] != surfOwners[edge->surf] ) {
			continue;
		}
		facing = DotProduct( other->normal, edge->normal );
		R_EdgeSide( other, otherSide );
		if ( facing > 0.999f && R_ColoursDiffer( surfs, edge, other ) && DotProduct( side, otherSide ) < 0 ) {
			continue;
		}
		if ( facing > 0.999f || ( facing < -0.999f && DotProduct( side, otherSide ) > 0 ) ) {
			return qfalse;		// it goes on, or they are back to back
		}
		if ( r_smoothEdges->integer < 2 && DotProduct( otherSide, edge->normal ) > 0.1f ) {
			return qfalse;
		}

		// behind a flat surface that goes on across the edge?
		if ( DotProduct( side, other->normal ) > -0.1f ) {
			continue;
		}
		for ( j = edges[i].next ; j >= 0 ; j = edges[j].next ) {
			const edge_t	*third = &edges[j];
			vec3_t			thirdSide;

			if ( third == edge || memcmp( third->key, edge->key, sizeof( edge->key ) )
				|| surfOwners[third->surf] != surfOwners[edge->surf]
				|| DotProduct( third->normal, other->normal ) < 0.999f ) {
				continue;
			}
			R_EdgeSide( third, thirdSide );
			if ( DotProduct( otherSide, thirdSide ) < 0 ) {
				return qfalse;
			}
		}
	}
	return qtrue;
}

/*
================
R_InTriangle

For a point in the triangle's plane
================
*/
static qboolean R_InTriangle( const vec3_t point, const edge_t *tri ) {
	int i, sign = 0;

	for ( i = 0 ; i < 3 ; i++ ) {
		vec3_t	along, to, cross;
		float	d;

		VectorSubtract( tri[( i + 1 ) % 3].start, tri[i].start, along );
		VectorSubtract( point, tri[i].start, to );
		CrossProduct( along, to, cross );
		d = DotProduct( cross, tri->normal );
		if ( d * sign < 0 ) {
			return qfalse;
		}
		sign = d < 0 ? -1 : 1;
	}
	return qtrue;
}

/*
================
R_EdgeHidden

Whether an edge belongs to a side that is inside of something solid: then there are two
other surfaces that go different ways from it, and it's behind both.  The blocks that
doors and such are made of can have different sizes, so their edges aren't always in the
same place.
================
*/
static qboolean R_EdgeHidden( const edge_t *edge, const edge_t *edges, int first, int last ) {
	vec3_t		along, middle, side, way;
	qboolean	found = qfalse;
	int			i, j;

	for ( i = 0 ; i < 3 ; i++ ) {
		middle[i] = ( edge->key[i] + edge->key[i + 3] ) * 0.5f / EDGE_GRID;
		along[i] = edge->key[i + 3] - edge->key[i];
	}
	VectorNormalize( along );
	R_EdgeSide( edge, side );

	// each triangle has three edges in a row
	for ( i = first ; i < last ; i += 3 ) {
		const edge_t	*tri = &edges[i];
		vec3_t			to, across, point;

		VectorSubtract( middle, tri->start, to );
		if ( fabs( DotProduct( to, tri->normal ) ) > 0.2f || fabs( DotProduct( along, tri->normal ) ) > 0.01f
			|| DotProduct( side, tri->normal ) > -0.1f ) {
			continue;
		}
		CrossProduct( along, tri->normal, across );
		for ( j = 0 ; j < 2 ; j++ ) {
			VectorMA( middle, 0.5f, across, point );
			if ( R_InTriangle( point, tri ) ) {
				if ( found && DotProduct( across, way ) < 0.9f ) {
					return qtrue;
				}
				VectorCopy( across, way );
				found = qtrue;
			}
			VectorNegate( across, across );
		}
	}
	return qfalse;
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
	int				*owners;
	int				i, j, k, l, numGrids = 0, joins = 0, start = ri.Milliseconds();

	grids = ri.Hunk_AllocateTempMemory( ( numSurfs + 1 ) * sizeof( *grids ) );
	owners = ri.Hunk_AllocateTempMemory( ( numSurfs + 1 ) * sizeof( *owners ) );
	for ( i = 0 ; i < numSurfs ; i++ ) {
		srfGridMesh_t *grid = (srfGridMesh_t *)surfs[i].data;

		if ( *surfs[i].data != SF_GRID || !R_WantsSmoothEdges( surfs[i].shader ) ) {
			continue;
		}
		grid->edges = ri.Hunk_Alloc( sizeof( *grid->edges ), h_low );
		grid->edges->image = surfs[i].shader->stages[0]->bundle[0].image[0];
		grid->edges->twoSided = surfs[i].shader->cullType == CT_TWO_SIDED;
		owners[numGrids] = surfOwners[i];
		grids[numGrids++] = grid;
	}

	for ( i = 0 ; i < numGrids ; i++ ) {
		for ( j = i ; j < numGrids ; j++ ) {
			if ( owners[i] != owners[j] ) {
				continue;
			}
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
						if ( i == j && k == RIM_LEFT && l == RIM_RIGHT ) {
							grids[i]->edges->wrapsAcross = qtrue;
						} else if ( i == j && k == RIM_TOP && l == RIM_BOTTOM ) {
							grids[i]->edges->wrapsDown = qtrue;
						}
						joins++;
					}
				}
			}
		}
	}
	ri.Hunk_FreeTempMemory( owners );
	ri.Hunk_FreeTempMemory( grids );

	if ( numGrids ) {
		ri.Printf( PRINT_ALL, "Smooth curves: %d, joined in %d places, found in %d ms\n",
			numGrids, joins, ri.Milliseconds() - start );
	}
}

/*
================
R_EdgeInset

Right at the edge of a wall its texture has often started again, and there the lines would
get the colour of the opposite side.  Finds the way to go in the texture to stay off that.
================
*/
static void R_EdgeInset( const edge_t *edge, const edgeMesh_t *mesh, const image_t *image, float inset[2] ) {
	const float	*a = (const float *)( mesh->xyz + edge->a * mesh->stride );
	const float	*b = (const float *)( mesh->xyz + edge->b * mesh->stride );
	const float	*sta = (const float *)( mesh->st + edge->a * mesh->stride );
	const float	*stb = (const float *)( mesh->st + edge->b * mesh->stride );
	const float	*stc = (const float *)( mesh->st + edge->c * mesh->stride );
	vec3_t		along, across;
	float		length, where, texels, scale;
	int			i;

	inset[0] = inset[1] = 0;
	VectorSubtract( b, a, along );
	VectorSubtract( edge->apex, a, across );
	length = DotProduct( along, along );
	if ( length <= 0 ) {
		return;
	}

	// straight across, from the edge to the corner opposite it
	where = DotProduct( across, along ) / length;
	for ( i = 0 ; i < 2 ; i++ ) {
		inset[i] = stc[i] - sta[i] - where * ( stb[i] - sta[i] );
	}
	texels = sqrt( Square( inset[0] * image->uploadWidth ) + Square( inset[1] * image->uploadHeight ) );
	scale = texels > 2 * EDGE_INSET ? EDGE_INSET / texels : 0.5f;
	inset[0] *= scale;
	inset[1] *= scale;
}

/*
================
R_BuildEdges
================
*/
void R_BuildEdges( world_t *world ) {
	msurface_t	*surfs = world->surfaces;
	int			numSurfs = world->numsurfaces;
	int			i, j, k, count = 0, next = 0, shown = 0, walls = 0, start = ri.Milliseconds();
	int			partFirst = 0, partLast = 0;
	int			*hashes, *heads;
	edge_t		*edges;
	edgeMesh_t	mesh;

	numEdgeVerts = numEdgeRuns = 0;
	statViews = statEdges = statCurves = statModels = statDropped = 0;
	if ( !r_smoothEdges->integer ) {
		return;
	}

	// doors and the like move, so they don't continue the walls next to them
	surfOwners = ri.Hunk_AllocateTempMemory( ( numSurfs + 1 ) * sizeof( *surfOwners ) );
	Com_Memset( surfOwners, 0, numSurfs * sizeof( *surfOwners ) );
	for ( i = 0 ; i < tr.numModels ; i++ ) {
		const bmodel_t *part = tr.models[i]->type == MOD_BRUSH ? tr.models[i]->bmodel : NULL;

		if ( part && part != world->bmodels ) {
			for ( j = 0 ; j < part->numSurfaces ; j++ ) {
				surfOwners[part->firstSurface - surfs + j] = i;
			}
		}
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
		ri.Hunk_FreeTempMemory( surfOwners );
		surfOwners = NULL;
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
	for ( i = 0 ; i < next ; i++ ) {
		int surf = edges[i].surf;

		if ( surfOwners[surf] && i >= partLast ) {
			partFirst = i;
			for ( partLast = i ; partLast < next && surfOwners[edges[partLast].surf] == surfOwners[surf] ; partLast++ ) {
			}
		}
		edges[i].shows = R_WantsSmoothEdges( surfs[surf].shader ) && R_EdgeShows( surfs, &edges[i], edges, heads[i] )
			&& !( surfOwners[surf] && R_EdgeHidden( &edges[i], edges, partFirst, partLast ) );
	}

	for ( i = 0 ; i < next ; i = j ) {
		int				surf = edges[i].surf, used = 0;
		float			inset[2];
		surfaceEdges_t	*out;

		for ( j = i ; j < next && edges[j].surf == surf ; j++ ) {
			used += edges[j].shows;
		}
		if ( !used ) {
			continue;
		}

		R_GetEdgeMesh( &surfs[surf], &mesh );
		out = ri.Hunk_Alloc( sizeof( *out ) + ( used * 2 - 1 ) * sizeof( out->verts[0] ), h_low );
		out->image = surfs[surf].shader->stages[0]->bundle[0].image[0];
		out->oneSided = !mesh.normal && surfs[surf].shader->cullType == CT_FRONT_SIDED;
		VectorCopy( mesh.flat, out->normal );
		out->dist = DotProduct( edges[i].start, out->normal );
		out->pairs = ri.Hunk_Alloc( used * sizeof( *out->pairs ), h_low );
		out->numVerts = 0;
		for ( k = i ; k < j ; k++ ) {
			int end;

			if ( !edges[k].shows ) {
				continue;
			}
			R_PairEdge( surfs, &edges[k], edges, heads[k], &out->pairs[out->numVerts / 2] );
			R_EdgeInset( &edges[k], &mesh, out->image, inset );
			for ( end = 0 ; end < 2 ; end++ ) {
				edgeVert_t	*v = &out->verts[out->numVerts++];
				int			index = ( end ? edges[k].b : edges[k].a ) * mesh.stride;

				Com_Memcpy( v->xyz, mesh.xyz + index, sizeof( v->xyz ) );
				Com_Memcpy( v->st, mesh.st + index, sizeof( v->st ) );
				v->st[0] += inset[0];
				v->st[1] += inset[1];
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
	ri.Hunk_FreeTempMemory( surfOwners );
	surfOwners = NULL;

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
		ri.Printf( PRINT_ALL, "Smooth edges: %.0f in each view, %.0f of them on curves, %.0f on models, %.0f too many\n",
			statEdges / statViews, statCurves / statViews, statModels / statViews, statDropped / statViews );
		ri.Printf( PRINT_ALL, "Smooth models: %d surfaces, prepared in %d ms\n", numModelEdges - 1, modelMsec );
	}
	numEdgeVerts = numEdgeRuns = 0;
	statViews = statEdges = statCurves = statModels = statDropped = 0;
}

/*
================
RB_PlaceEdgeVert

From where something is in a model, or a part of the map that moves, to where that is in
the world
================
*/
static void RB_PlaceEdgeVert( const float *in, float *out ) {
	const orientationr_t	*or = &backEnd.or;
	int						i;

	for ( i = 0 ; i < 3 ; i++ ) {
		out[i] = or->origin[i] + in[0] * or->axis[0][i] + in[1] * or->axis[1][i] + in[2] * or->axis[2][i];
	}
}

/*
================
RB_FindEdgeEye

The viewer from the model's point of view, which may be larger than normal
================
*/
static void RB_FindEdgeEye( vec3_t eye ) {
	const orientationr_t	*or = &backEnd.or;
	vec3_t					delta;
	int						i;

	VectorSubtract( backEnd.viewParms.or.origin, or->origin, delta );
	for ( i = 0 ; i < 3 ; i++ ) {
		float size = DotProduct( or->axis[i], or->axis[i] );

		eye[i] = size > 0 ? DotProduct( delta, or->axis[i] ) / size : 0;
	}
}

/*
================
RB_EdgeRun

The lines with this texture, there has to be room for another
================
*/
static edgeRun_t *RB_EdgeRun( image_t *image, qboolean depthHack ) {
	edgeRun_t *run = numEdgeRuns ? &edgeRuns[numEdgeRuns - 1] : NULL;

	if ( !run || run->image != image || run->depthHack != depthHack ) {
		run = &edgeRuns[numEdgeRuns++];
		run->image = image;
		run->depthHack = depthHack;
		run->first = numEdgeVerts;
		run->count = 0;
	}
	return run;
}

/*
================
RB_GoodLine

Whether to draw this line, instead of the one of the surface on the other side
================
*/
static qboolean RB_GoodLine( const edgePair_t *pair, const edgeVert_t *ends, const vec3_t viewer ) {
	vec3_t		eye;
	float		facing, other;
	qboolean	lowest;
	int			i;

	if ( pair->kind == PAIR_NONE ) {
		return qtrue;
	}

	// this has to be the same for both of them, so use the middle
	for ( i = 0 ; i < 3 ; i++ ) {
		eye[i] = viewer[i] - ( ends[0].xyz[i] + ends[1].xyz[i] ) * 0.5f;
	}
	facing = DotProduct( eye, pair->normal );
	if ( pair->kind == PAIR_FLAT ) {
		return facing > 0 || ( facing == 0 && pair->first );
	}
	other = DotProduct( eye, pair->otherNormal );
	if ( other <= 0 ) {
		return qtrue;
	}
	lowest = facing < other || ( facing == other && pair->first );
	return pair->kind == PAIR_INSIDE ? lowest : !lowest;
}

/*
================
RB_AddEdges

Called for each surface that is drawn, remembers its edges for later
================
*/
void RB_AddEdges( const surfaceEdges_t *edges, int dlightBits ) {
	qboolean	moves = backEnd.currentEntity != &tr.worldEntity;
	edgeRun_t	*run;
	vec3_t		viewer;
	int			i;

	// lines wouldn't have the light or the fog on them
	if ( dlightBits || tess.fogNum || ( moves && !r_smoothMovers->integer ) ) {
		return;
	}
	if ( numEdgeVerts + edges->numVerts > MAX_EDGE_VERTS || numEdgeRuns == MAX_EDGE_RUNS ) {
		statDropped += edges->numVerts / 2;
		return;
	}

	// surfaces that are just turned away get here as well, OpenGL is to leave them out
	RB_FindEdgeEye( viewer );
	if ( edges->oneSided && DotProduct( viewer, edges->normal ) <= edges->dist ) {
		return;
	}

	run = RB_EdgeRun( edges->image, qfalse );
	for ( i = 0 ; i < edges->numVerts ; i += 2 ) {
		const edgeVert_t	*from = &edges->verts[i];
		edgeVert_t			*to = &edgeVerts[numEdgeVerts];

		if ( r_smoothPairs->integer && !RB_GoodLine( &edges->pairs[i / 2], from, viewer ) ) {
			continue;
		}
		to[0] = from[0];
		to[1] = from[1];
		if ( moves ) {
			RB_PlaceEdgeVert( from[0].xyz, to[0].xyz );
			RB_PlaceEdgeVert( from[1].xyz, to[1].xyz );
		}
		numEdgeVerts += 2;
		run->count += 2;
	}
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
		if ( backEnd.currentEntity != &tr.worldEntity ) {
			RB_PlaceEdgeVert( a->xyz, out->xyz );
		} else {
			VectorCopy( a->xyz, out->xyz );
		}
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
static int RB_CurveFacing( const vec3_t viewer, const drawVert_t *a, const drawVert_t *b, const drawVert_t *c,
		qboolean *steep ) {
	vec3_t	u, v, normal, eye;
	float	d, size;

	VectorSubtract( b->xyz, a->xyz, u );
	VectorSubtract( c->xyz, a->xyz, v );
	CrossProduct( v, u, normal );		// front sides are clockwise
	size = DotProduct( normal, normal );
	if ( size < 0.001f ) {
		return 0;
	}
	VectorSubtract( viewer, a->xyz, eye );
	d = DotProduct( normal, eye );
	*steep = d * d < 0.16f * size * DotProduct( eye, eye );
	return d > 0 ? 1 : -1;
}

/*
================
RB_LastFacing

The same for the right and bottom of a square, for curves that wrap around
================
*/
static int RB_LastFacing( const vec3_t viewer, const drawVert_t *top, const drawVert_t *bottom, const int *columns, int j ) {
	const drawVert_t	*b = top + columns[j + 1], *c = bottom + columns[j];
	qboolean			steep;
	int					facing = RB_CurveFacing( viewer, b, c, bottom + columns[j + 1], &steep );

	return facing ? facing : RB_CurveFacing( viewer, top + columns[j], c, b, &steep );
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
	vec3_t				viewer;
	int					i, j;

	if ( !r_smoothCurves->integer || dlightBits || tess.fogNum
		|| ( backEnd.currentEntity != &tr.worldEntity && !r_smoothMovers->integer ) ) {
		return;
	}
	if ( numEdgeRuns == MAX_EDGE_RUNS ) {
		statDropped++;
		return;
	}
	run = RB_EdgeRun( edges->image, qfalse );
	RB_FindEdgeEye( viewer );

#define SHOWS( facing )		( ( facing ) > 0 || ( edges->twoSided && ( facing ) ) )
#define TURNS( one, other )	( ( one ) * ( other ) < 0 )

	if ( edges->wrapsDown ) {
		for ( j = 0 ; j < numColumns - 1 ; j++ ) {
			above[j] = RB_LastFacing( viewer, grid->verts + rows[numRows - 2] * grid->width,
				grid->verts + rows[numRows - 1] * grid->width, columns, j );
		}
	}
	for ( i = 0 ; i < numRows - 1 ; i++ ) {
		const drawVert_t	*top = grid->verts + rows[i] * grid->width;
		const drawVert_t	*bottom = grid->verts + rows[i + 1] * grid->width;
		int					left = edges->wrapsAcross ? RB_LastFacing( viewer, top, bottom, columns, numColumns - 2 ) : 0;

		for ( j = 0 ; j < numColumns - 1 ; j++ ) {
			const drawVert_t	*a = top + columns[j], *b = top + columns[j + 1];
			const drawVert_t	*c = bottom + columns[j], *d = bottom + columns[j + 1];
			qboolean			steep[2] = { qfalse, qfalse };
			int					first = RB_CurveFacing( viewer, a, c, b, &steep[0] );
			int					second = RB_CurveFacing( viewer, b, c, d, &steep[1] );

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

			if ( i || edges->wrapsDown ? TURNS( above[j], first ) : SHOWS( first ) && ( steep[0] || !edges->joined[RIM_TOP] ) ) {
				RB_AddCurveLine( run, a, b );
			}
			if ( j || edges->wrapsAcross ? TURNS( left, first ) : SHOWS( first ) && ( steep[0] || !edges->joined[RIM_LEFT] ) ) {
				RB_AddCurveLine( run, a, c );
			}
			if ( i == numRows - 2 && !edges->wrapsDown && SHOWS( second ) && ( steep[1] || !edges->joined[RIM_BOTTOM] ) ) {
				RB_AddCurveLine( run, c, d );
			}
			if ( j == numColumns - 2 && !edges->wrapsAcross && SHOWS( second ) && ( steep[1] || !edges->joined[RIM_RIGHT] ) ) {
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
R_ResetModelEdges
================
*/
void R_ResetModelEdges( void ) {
	numModelEdges = 1;
	modelMsec = 0;
	numNoted = 0;
}

/*
================
R_BuildModelEdges

Finds out which triangles of a model are next to each other
================
*/
void R_BuildModelEdges( md3Surface_t *surface ) {
	const md3XyzNormal_t	*xyz = (const md3XyzNormal_t *)( (const byte *)surface + surface->ofsXyzNormals );
	const md3Triangle_t		*tris = (const md3Triangle_t *)( (const byte *)surface + surface->ofsTriangles );
	int						numVerts = surface->numVerts, numTris = surface->numTriangles;
	int						last = ( surface->numFrames - 1 ) * numVerts;
	int						hashes[MODEL_HASH];
	int						*same, *next, i, j, k, count = 0, start = ri.Milliseconds();
	modelEdge_t				*edges;
	modelEdges_t			*out;

	surface->flags = 0;
	if ( !r_smoothEdges->integer || numModelEdges == MAX_MODEL_EDGES || numVerts < 3 || numTris < 1
		|| surface->numFrames < 1 ) {
		return;
	}
	same = ri.Malloc( numVerts * sizeof( *same ) );
	next = ri.Malloc( MAX( numVerts, numTris * 3 ) * sizeof( *next ) );
	edges = ri.Malloc( numTris * 3 * sizeof( *edges ) );

	// vertexes in the same place, in the first frame and the last
	Com_Memset( hashes, -1, sizeof( hashes ) );
	for ( i = 0 ; i < numVerts ; i++ ) {
		int hash = ( xyz[i].xyz[0] * 73 + xyz[i].xyz[1] * 179 + xyz[i].xyz[2] * 283 ) & ( MODEL_HASH - 1 );

		for ( j = hashes[hash] ; j >= 0 ; j = next[j] ) {
			if ( !memcmp( xyz[i].xyz, xyz[j].xyz, sizeof( xyz->xyz ) )
				&& !memcmp( xyz[last + i].xyz, xyz[last + j].xyz, sizeof( xyz->xyz ) ) ) {
				break;
			}
		}
		same[i] = j >= 0 ? j : i;
		if ( j < 0 ) {
			next[i] = hashes[hash];
			hashes[hash] = i;
		}
	}

	Com_Memset( hashes, -1, sizeof( hashes ) );
	for ( i = 0 ; i < numTris ; i++ ) {
		for ( k = 0 ; k < 3 ; k++ ) {
			int a = tris[i].indexes[k], b = tris[i].indexes[( k + 1 ) % 3];
			int hash;

			if ( a < 0 || b < 0 || a >= numVerts || b >= numVerts ) {
				count = 0;		// broken
				i = numTris;
				break;
			}
			if ( same[a] == same[b] ) {
				continue;
			}
			hash = ( same[a] + same[b] ) * 31 & ( MODEL_HASH - 1 );
			for ( j = hashes[hash] ; j >= 0 ; j = next[j] ) {
				// the neighbour has it the other way around
				if ( edges[j].tris[1] < 0 && same[edges[j].verts[0][0]] == same[b]
					&& same[edges[j].verts[0][1]] == same[a] ) {
					break;
				}
			}
			if ( j >= 0 ) {
				edges[j].tris[1] = i;
				edges[j].verts[1][0] = a;
				edges[j].verts[1][1] = b;
				continue;
			}
			edges[count].tris[0] = i;
			edges[count].tris[1] = -1;
			edges[count].verts[0][0] = edges[count].verts[1][0] = a;
			edges[count].verts[0][1] = edges[count].verts[1][1] = b;
			next[count] = hashes[hash];
			hashes[hash] = count++;
		}
	}

	if ( count ) {
		out = ri.Hunk_Alloc( sizeof( *out ) + ( count - 1 ) * sizeof( *edges ), h_low );
		out->numEdges = count;
		Com_Memcpy( out->edges, edges, count * sizeof( *edges ) );
		modelEdges[numModelEdges] = out;
		surface->flags = numModelEdges++;
	}
	ri.Free( edges );
	ri.Free( next );
	ri.Free( same );
	modelMsec += ri.Milliseconds() - start;
}

/*
================
RB_NoteModelEdges

Called before a surface of a model is added to the batch
================
*/
void RB_NoteModelEdges( const md3Surface_t *surface ) {
	if ( numNoted < MAX_NOTED ) {
		noted[numNoted].surface = surface;
		noted[numNoted].firstVert = tess.numVertexes;
		numNoted++;
	}
}

void RB_ForgetModelEdges( void ) {
	numNoted = 0;
}

/*
================
RB_ModelStage

The one with the model's own texture, or NULL if one line can't look like the model
================
*/
static const shaderStage_t *RB_ModelStage( void ) {
	const shaderStage_t	*found = NULL;
	int					i;

	if ( tess.shader->sort != SS_OPAQUE || tess.shader->entityMergable ) {
		return NULL;
	}
	for ( i = 0 ; i < MAX_SHADER_STAGES && tess.xstages[i] ; i++ ) {
		const shaderStage_t	*stage = tess.xstages[i];
		int					blend = stage->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );

		if ( stage->rgbGen == CGEN_LIGHTING_DIFFUSE && stage->bundle[0].tcGen == TCGEN_TEXTURE
			&& !stage->bundle[0].numTexMods && stage->bundle[0].numImageAnimations <= 1
			&& !stage->bundle[0].isVideoMap && !( stage->stateBits & GLS_ATEST_BITS )
			&& ( !blend || blend == ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO )
				|| blend == ( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA ) ) ) {
			found = stage;
		} else if ( blend != ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE ) ) {
			// anything but a glow on top can change the colour completely
			found = NULL;
		}
	}
	return found;
}

/*
================
RB_AddModelEdges

Called when a batch has been drawn, while its vertexes and colours are still there.
The lines are moved to where they are in the world, as they get drawn later.
================
*/
void RB_AddModelEdges( void ) {
	static signed char		facing[SHADER_MAX_INDEXES / 3];
	const shaderStage_t		*stage;
	edgeRun_t				*run;
	vec3_t					eye;
	qboolean				twoSided;
	int						i, j, k, count = numNoted;

	numNoted = 0;
	if ( !count || !r_smoothModels->integer || tess.fogNum || numEdgeRuns == MAX_EDGE_RUNS ) {
		return;
	}
	stage = RB_ModelStage();
	if ( !stage ) {
		return;
	}
	if ( tess.xstages[1] ) {
		RB_CalcDiffuseColor( (unsigned char *)tess.svars.colors );	// another stage's are there now
	}
	run = RB_EdgeRun( stage->bundle[0].image[0], ( backEnd.currentEntity->e.renderfx & RF_DEPTHHACK ) != 0 );
	twoSided = tess.shader->cullType == CT_TWO_SIDED;

	RB_FindEdgeEye( eye );

	for ( i = 0 ; i < count ; i++ ) {
		const md3Surface_t	*surface = noted[i].surface;
		const modelEdges_t	*edges = modelEdges[surface->flags];
		const int			*index = (const int *)( (const byte *)surface + surface->ofsTriangles );
		int					first = noted[i].firstVert;

		for ( j = 0 ; j < surface->numTriangles ; j++, index += 3 ) {
			const float	*a = tess.xyz[first + index[0]], *b = tess.xyz[first + index[1]];
			const float	*c = tess.xyz[first + index[2]];
			vec3_t		u, v, normal;
			float		d;

			VectorSubtract( b, a, u );
			VectorSubtract( c, a, v );
			CrossProduct( v, u, normal );		// front sides are clockwise
			d = ( eye[0] - a[0] ) * normal[0] + ( eye[1] - a[1] ) * normal[1] + ( eye[2] - a[2] ) * normal[2];
			facing[j] = d > 0;
		}

		for ( j = 0 ; j < edges->numEdges ; j++ ) {
			const modelEdge_t	*edge = &edges->edges[j];
			int					side = !facing[edge->tris[0]];	// that is seen
			edgeVert_t			*out;

			if ( edge->tris[1] >= 0 ? facing[edge->tris[0]] == facing[edge->tris[1]] : side && !twoSided ) {
				continue;
			}
			if ( numEdgeVerts + 2 > MAX_EDGE_VERTS ) {
				statDropped++;
				continue;
			}
			out = &edgeVerts[numEdgeVerts];
			for ( k = 0 ; k < 2 ; k++, out++ ) {
				int vert = first + edge->verts[side][k];

				RB_PlaceEdgeVert( tess.xyz[vert], out->xyz );
				out->st[0] = tess.texCoords[vert][0][0];
				out->st[1] = tess.texCoords[vert][0][1];
				Com_Memcpy( out->color, &tess.svars.colors[vert], sizeof( out->color ) );
				out->color[3] = 255;
			}
			numEdgeVerts += 2;
			run->count += 2;
			statModels++;
		}
	}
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

Called when all solid surfaces of the view are there.  depthHack says how the depth range
is set now.
================
*/
void RB_DrawEdges( qboolean depthHack ) {
	float		matrix[16];
	qboolean	hadDepthHack = depthHack;
	int			i;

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
		if ( edgeRuns[i].depthHack != depthHack ) {
			depthHack = edgeRuns[i].depthHack;
			qglDepthRange( 0, depthHack ? 0.3 : 1 );
		}
		GL_Bind( edgeRuns[i].image );
		RB_BlurEdges( r_smoothEdgeBlur->value, qtrue );
		glDrawArrays( GL_LINES, edgeRuns[i].first, edgeRuns[i].count );
		RB_BlurEdges( 0, qtrue );
	}
	RB_BlurEdges( 0, qfalse );

	glLineWidth( 1 );
	qglDisable( GL_LINE_SMOOTH );
	if ( depthHack != hadDepthHack ) {
		qglDepthRange( 0, hadDepthHack ? 0.3 : 1 );
	}
	qglLoadMatrixf( backEnd.or.modelMatrix );
	numEdgeVerts = numEdgeRuns = 0;
}

#endif
