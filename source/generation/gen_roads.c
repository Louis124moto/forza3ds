/* The road network lives on a 32 m lattice with eight directions, so that two
 * roads can only meet at a node: never on top of each other, never glued side
 * by side, never crossing between two nodes. Town grids are laid first, then an
 * A* search follows the natural relief and merges into what already exists.
 * Every junction is a flat node where arms leave at 90 degrees or more.
 *
 * Right after the main ring, a few straight roads are driven through the
 * hills that stand in the way: the profile stays flat while the ground rises
 * above it, and that part becomes a tunnel.
 *
 * The finished graph is cut into stretches between junctions; each one is
 * rounded, resampled every 8 m and given a profile limited in grade. The ground
 * is then cut and filled to meet it. */
#include "gen.h"
#include <string.h>

/* Spacing of the router's nodes: 32 m, doubled on the largest islands. */
#define RCELL 32.0f
#define PIECE_MAX 1600
#define CHAIN_NODES 220     /* longer stretches are cut in two */
#define ATTEMPTS 4
#define FLAT_RUN 12.0f      /* length that stays level next to junctions */
#define DIRS 8
#define SMOOTHING 2         /* strongest level */

/* Tunnel lines, in lattice edges, approaches included. */
#define TUNNEL_EDGES_MIN 6
#define TUNNEL_EDGES_MAX 18
#define TUNNEL_GRADE 0.06f
/* The ground over a bored stretch stands at least this high above the road. */
#define TUNNEL_COVER 7.0f
/* Coarser ground smears the cuttings at the mouths: more rock above is asked for. */
#define COVER_NEED(g) (TUNNEL_COVER + ((g)->w->stride > 1 ? 3.0f * (float)(g)->w->stride : 0.0f))
#define TUNNEL_SHORTEST 48.0f
#define TUNNEL_CANDIDATES 160
/* Marks of the lattice nodes a tunnel runs through. */
enum { NODE_OPEN = 0, NODE_BORED = 1, NODE_END = 2, NODE_BUILDING = 3 };

typedef struct { float key; int32_t node; } Item;

typedef struct {
	uint32_t start;        /* in "path nodes" */
	uint16_t count;
	uint8_t type, level;
} Chain;

typedef struct {
	F3DSGen *g;
	int rn, nodes;
	float cell;            /* metres between nodes */
	float *height;         /* terrain at each node */
	float *nodeY;          /* road height, once a node carries a road */
	float *cost, *anchor, *run;
	int32_t *parent;
	uint8_t *blocked;      /* sea or lake */
	uint8_t *river;
	uint8_t *mask;         /* one bit per direction with a road */
	uint8_t *types;        /* four per node: directions 0..3 */
	uint8_t *from;         /* direction of arrival during a search */
	uint8_t *closed;
	uint8_t *tunnel;       /* NODE_*: no road may branch off these */
	Item *heap;
	int heapCount, heapCapacity;
	int32_t *path;
	float *px, *pz, *py, *sx, *sz;
	int scenic;            /* 0 plain, 1 corniche (hugs the sea cliffs), 2 pass (seeks the heights) */
} Router;

static const int dirX[DIRS] = { 1, 1, 0, -1, -1, -1, 0, 1 };
static const int dirZ[DIRS] = { 0, 1, 1, 1, 0, -1, -1, -1 };

static const float grade_limit[F3DS_ROAD_TYPE_COUNT] = { 0.105f, 0.135f, 0.08f, 0.19f, 0.23f, 0.07f };
static const float radius_limit[F3DS_ROAD_TYPE_COUNT] = { 30.0f, 20.0f, 14.0f, 14.0f, 12.0f, 40.0f };

float road_half_width(int type)
{
	static const float half[F3DS_ROAD_TYPE_COUNT] = { 6.5f, 5.5f, 5.5f, 4.0f, 3.1f, 8.5f };
	return half[(unsigned)type < F3DS_ROAD_TYPE_COUNT ? type : 0];
}

/* --------------------------------------------------------------- lattice -- */

static float node_x(const Router *r, int n) { return (float)(n % r->rn) * r->cell - r->g->w->half; }
static float node_z(const Router *r, int n) { return (float)(n / r->rn) * r->cell - r->g->w->half; }

static int node_at(const Router *r, float x, float z)
{
	const float half = r->g->w->half;
	const int i = gen_clampi((int)lroundf((x + half) / r->cell), 0, r->rn - 1);
	const int j = gen_clampi((int)lroundf((z + half) / r->cell), 0, r->rn - 1);
	return j * r->rn + i;
}

/* The neighbour in a direction, or -1 at the border. */
static int step_to(const Router *r, int n, int d)
{
	const int x = n % r->rn + dirX[d], z = n / r->rn + dirZ[d];
	return x < 1 || z < 1 || x >= r->rn - 1 || z >= r->rn - 1 ? -1 : z * r->rn + x;
}

static uint8_t *edge_type(const Router *r, int n, int d)
{
	if (d >= 4) {
		n = step_to(r, n, d);
		d -= 4;
	}
	return &r->types[n * 4 + d];
}

static bool has_edge(const Router *r, int n, int d) { return (r->mask[n] >> d) & 1u; }

/* The other diagonal of the cell is a road: this one would cross it. */
static bool would_cross(const Router *r, int n, int d)
{
	if (!(d & 1))
		return false;
	const int corner = n + dirX[d];
	for (int k = 1; k < DIRS; k += 2)
		if (dirX[k] == -dirX[d] && dirZ[k] == dirZ[d])
			return has_edge(r, corner, k);
	return false;
}

/* Eighths of a turn between two directions, 0..4. */
static int turn_steps(int a, int b)
{
	const int d = (a - b + DIRS) % DIRS;
	return d > 4 ? DIRS - d : d;
}

/* A new arm may join a node when it leaves every other arm at 90 degrees or
 * more. */
static bool angle_free(const Router *r, int n, int d)
{
	for (int k = 0; k < DIRS; ++k)
		if (has_edge(r, n, k) && turn_steps(k, d) < 2)
			return false;
	return true;
}

static void add_edge(Router *r, int n, int d, int type)
{
	const int m = step_to(r, n, d);
	r->mask[n] |= (uint8_t)(1u << d);
	r->mask[m] |= (uint8_t)(1u << ((d + 4) % DIRS));
	*edge_type(r, n, d) = (uint8_t)type;
}

/* --------------------------------------------------------------- heights -- */

/* Highest water level on the corners of the surrounding biome cell, the same
 * rule as world_water_level(). */
static float water_near(const F3DSGen *g, float x, float z)
{
	const int bn = g->w->bn;
	const int i = gen_clampi((int)((x + g->w->half) / g->w->biomeCell), 0, bn - 2);
	const int j = gen_clampi((int)((z + g->w->half) / g->w->biomeCell), 0, bn - 2);
	const float *p = &g->wlevel[j * bn + i];
	return fmaxf(fmaxf(p[0], p[1]), fmaxf(p[bn], p[bn + 1]));
}

/* How far a road stays above water nearby, even in a cutting. */
#define DRY_MARGIN 0.4f

/* The lowest a road may go here because of water nearby. */
static float dry_floor(const F3DSGen *g, float x, float z)
{
	const float water = water_near(g, x, z);
	return water != WORLD_DRY ? water + DRY_MARGIN : -1e9f;
}

/* Height of a road point before levelling: the ground, or over the water. */
static float natural_height(const F3DSGen *g, float x, float z, float *minimum)
{
	for (int i = 0; i < g->lineCount; ++i) {
		/* A tunnel does not care about the hill above it. */
		const F3DSTunnelLine *l = &g->lines[i];
		const float dx = l->bx - l->ax, dz = l->bz - l->az;
		const float u = ((x - l->ax) * dx + (z - l->az) * dz) / (dx * dx + dz * dz);
		if (u < -0.001f || u > 1.001f || hypotf(x - l->ax - dx * u, z - l->az - dz * u) > 1.5f)
			continue;
		*minimum = 1.1f;
		return lerpf(l->ay, l->by, clampf(u, 0.0f, 1.0f));
	}
	const float h = gen_height_at(g, x, z);
	const float water = water_near(g, x, z);
	*minimum = water != WORLD_DRY && h < water + 0.6f ? water + 2.0f : 1.1f;
	return fmaxf(fmaxf(h, *minimum), dry_floor(g, x, z));
}

/* Fit a drivable profile to r->px / r->pz in r->py. hasA/hasB pin the ends to
 * existing heights. Returns the cut-and-fill badness, or a negative value if
 * impossible. */
static float profile(Router *r, int n, float limit, bool hasA, float ya, bool hasB, float yb)
{
	static float natural[PIECE_MAX], minimum[PIECE_MAX], s[PIECE_MAX], dry[PIECE_MAX];
	s[0] = 0.0f;
	for (int i = 0; i < n; ++i) {
		if (i)
			s[i] = s[i - 1] + hypotf(r->px[i] - r->px[i - 1], r->pz[i] - r->pz[i - 1]);
		natural[i] = natural_height(r->g, r->px[i], r->pz[i], &minimum[i]);
		r->py[i] = natural[i];
		dry[i] = dry_floor(r->g, r->px[i], r->pz[i]);
	}
	const float length = s[n - 1];
	if (hasA) r->py[0] = ya;
	if (hasB) r->py[n - 1] = yb;
	if (hasA && hasB && fabsf(yb - ya) > limit * length * 0.995f + 0.001f)
		return -1.0f;
	for (int pass = 0; pass < 40; ++pass)
		for (int i = 1; i + 1 < n; ++i)
			r->py[i] = fmaxf(0.5f * r->py[i] + 0.25f * (r->py[i - 1] + r->py[i + 1]), minimum[i]);
	/* Keep every point inside the cone reachable from the pinned ends, then
	 * limit the grade from one end to the other. */
	for (int i = 0; i < n; ++i) {
		float lo = -1e9f, hi = 1e9f;
		if (hasA) { lo = fmaxf(lo, ya - limit * s[i]); hi = fminf(hi, ya + limit * s[i]); }
		if (hasB) {
			lo = fmaxf(lo, yb - limit * (length - s[i]));
			hi = fminf(hi, yb + limit * (length - s[i]));
		}
		if (lo <= hi)
			r->py[i] = clampf(r->py[i], lo, hi);
	}
	if (hasB && !hasA)
		for (int i = n - 2; i >= 0; --i) {
			const float d = limit * (s[i + 1] - s[i]);
			r->py[i] = clampf(r->py[i], r->py[i + 1] - d, r->py[i + 1] + d);
		}
	else
		for (int i = 1; i < n; ++i) {
			const float d = limit * (s[i] - s[i - 1]);
			r->py[i] = clampf(r->py[i], r->py[i - 1] - d, r->py[i - 1] + d);
		}
	if (hasA) r->py[0] = ya;
	if (hasB) r->py[n - 1] = yb;
	/* A cutting beside a lake or a river stays above the water, with the
	 * slopes around it raised to match. */
	for (int i = hasA; i < n - hasB; ++i)
		r->py[i] = fmaxf(r->py[i], dry[i]);
	for (int i = 1; i < n - hasB; ++i)
		r->py[i] = fmaxf(r->py[i], r->py[i - 1] - limit * (s[i] - s[i - 1]));
	for (int i = n - 2; i >= (int)hasA; --i)
		r->py[i] = fmaxf(r->py[i], r->py[i + 1] - limit * (s[i + 1] - s[i]));
	float worst = 0.0f;
	for (int i = 0; i < n; ++i) {
		if (i && fabsf(r->py[i] - r->py[i - 1]) > limit * (s[i] - s[i - 1]) * 1.02f + 0.02f)
			return -1.0f;
		worst = fmaxf(worst, fabsf(r->py[i] - natural[i]));
	}
	return worst;
}

/* ---------------------------------------------------------------- search -- */

static bool heap_push(Router *r, float key, int32_t node)
{
	if (r->heapCount >= r->heapCapacity)
		return false;
	int i = r->heapCount++;
	while (i > 0) {
		const int p = (i - 1) / 2;
		if (r->heap[p].key <= key)
			break;
		r->heap[i] = r->heap[p];
		i = p;
	}
	r->heap[i].key = key;
	r->heap[i].node = node;
	return true;
}

static int32_t heap_pop(Router *r)
{
	const int32_t top = r->heap[0].node;
	const Item last = r->heap[--r->heapCount];
	int i = 0;
	for (;;) {
		int c = i * 2 + 1;
		if (c >= r->heapCount)
			break;
		if (c + 1 < r->heapCount && r->heap[c + 1].key < r->heap[c].key)
			++c;
		if (r->heap[c].key >= last.key)
			break;
		r->heap[i] = r->heap[c];
		i = c;
	}
	if (r->heapCount)
		r->heap[i] = last;
	return top;
}

/* Whether another road runs next to node m, away from where we come from. */
static bool beside_road(const Router *r, int m, int n)
{
	const int nx = n % r->rn, nz = n / r->rn;
	for (int d = 0; d < DIRS; ++d) {
		const int q = step_to(r, m, d);
		if (q < 0 || !r->mask[q])
			continue;
		if (abs(q % r->rn - nx) > 1 || abs(q / r->rn - nz) > 1)
			return true;
	}
	return false;
}

/* Cost factor of a new stretch of scenic road at a node: a corniche keeps to
 * the high ground just above the sea, a pass to the mountains. */
static float scenic_factor(const Router *r, int m)
{
	const float h = r->height[m];
	if (r->scenic == 1) {
		if (h < 5.0f || h > 140.0f * r->g->w->relief)
			return 1.0f;
		const int x = m % r->rn, z = m / r->rn;
		for (int k = 0; k < DIRS; ++k) {
			const int a = x + 2 * dirX[k], b = z + 2 * dirZ[k];
			if (a >= 0 && b >= 0 && a < r->rn && b < r->rn && r->blocked[b * r->rn + a] &&
			    !r->river[b * r->rn + a])
				return 0.3f;
		}
		return 1.0f;
	}
	return h > 70.0f * r->g->w->relief ? 0.65f : 1.0f;
}

/* Cheapest path between two nodes, left in r->path; returns its length in
 * nodes, or 0. */
static int search(Router *r, int start, int goal, int type, uint32_t seed, int attempt)
{
	/* Shortcuts avoid the existing roads, everything else follows them. */
	const float onRoad = type == F3DS_ROAD_HIDDEN || type == F3DS_ROAD_HIGHWAY ? 1.6f : r->scenic == 1 ? 0.9f : 0.34f;
	const float limit = grade_limit[type];
	const float gx = node_x(r, goal), gz = node_z(r, goal);
	for (int n = 0; n < r->nodes; ++n) {
		r->cost[n] = 1e30f;
		r->closed[n] = 0;
	}
	r->heapCount = 0;
	r->cost[start] = 0.0f;
	r->parent[start] = -1;
	r->from[start] = DIRS;
	float minimum;
	r->anchor[start] = r->mask[start] ? r->nodeY[start] :
		natural_height(r->g, node_x(r, start), node_z(r, start), &minimum);
	r->run[start] = r->mask[start] ? 0.0f : 1e6f;
	heap_push(r, 0.0f, start);
	while (r->heapCount) {
		const int n = heap_pop(r);
		if (r->closed[n])
			continue;
		r->closed[n] = 1;
		if (n == goal)
			break;
		const int arrived = r->from[n];
		for (int d = 0; d < DIRS; ++d) {
			const int m = step_to(r, n, d);
			if (m < 0 || r->closed[m] || (r->blocked[m] && m != goal && !r->mask[m]))
				continue;
			const bool existing = has_edge(r, n, d);
			if (r->tunnel[m] == NODE_BUILDING ||
			    (!existing && (r->tunnel[m] || r->tunnel[n])))
				continue;
			const int turn = arrived < DIRS ? turn_steps(arrived, d) : 0;
			const float len = r->cell * (d & 1 ? 1.41421356f : 1.0f);
			const float y = r->mask[m] ? r->nodeY[m] : r->height[m];
			if (!existing) {
				/* No hairpin on new asphalt. */
				if (turn > 2)
					continue;
				if (would_cross(r, n, d) || !angle_free(r, n, d) ||
				    !angle_free(r, m, (d + 4) % DIRS))
					continue;
				if (r->mask[n] && r->mask[m] &&
				    fabsf(r->nodeY[m] - r->nodeY[n]) > 0.9f * limit * (len - FLAT_RUN))
					continue;
			}
			/* A road far above or below must be reachable on a slope. */
			if (r->mask[m] && !existing &&
			    fabsf(r->nodeY[m] - r->anchor[n]) >
			    0.92f * limit * fmaxf(r->run[n] + len - FLAT_RUN, 4.0f))
				continue;
			const float from = r->mask[n] ? r->nodeY[n] : r->height[n];
			const float q = existing ? 0.0f : fabsf(y - from) / len / limit;
			float f = 1.0f + 0.45f * (noise2(seed, node_x(r, m) / 230.0f, node_z(r, m) / 230.0f) + 0.7f);
			f += (q * q * 2.2f + (q > 1.0f ? (q - 1.0f) * (22.0f + 20.0f * attempt) : 0.0f));
			if (r->river[m] && !existing)
				f += 5.0f;

			if (r->height[m] < 2.2f && !existing)
				f += 0.8f;
			if (!existing && r->scenic)
				f *= scenic_factor(r, m);
			if (existing)
				f *= onRoad;
			else if (r->mask[n] && r->mask[m])
				f *= 4.0f;            /* a link between two roads */
			else if (!r->mask[m] && beside_road(r, m, n))
				f *= 1.7f;            /* better to join than to run alongside */
			const float cost = r->cost[n] + len * f + (existing ? 0.0f : turn * turn * 7.0f);
			if (cost < r->cost[m]) {
				r->cost[m] = cost;
				r->parent[m] = n;
				r->from[m] = (uint8_t)d;
				r->anchor[m] = r->mask[m] ? r->nodeY[m] : r->anchor[n];
				r->run[m] = r->mask[m] ? 0.0f : r->run[n] + len;
				const float h = 0.34f * hypotf(node_x(r, m) - gx, node_z(r, m) - gz);
				if (!heap_push(r, cost + h, m))
					return 0;
			}
		}
	}
	if (!r->closed[goal])
		return 0;
	int count = 0;
	for (int n = goal; n >= 0 && count < PIECE_MAX; n = r->parent[n])
		r->path[count++] = n;
	if (r->path[count - 1] != start)
		return 0;
	/* Start first. */
	for (int i = 0; i < count / 2; ++i) {
		const int32_t t = r->path[i];
		r->path[i] = r->path[count - 1 - i];
		r->path[count - 1 - i] = t;
	}
	return count;
}

static int direction(const Router *r, int a, int b)
{
	const int dx = b % r->rn - a % r->rn, dz = b / r->rn - a / r->rn;
	for (int d = 0; d < DIRS; ++d)
		if (dirX[d] == dx && dirZ[d] == dz)
			return d;
	return -1;
}

/* Turns a found path into roads. The heights of the new nodes are fitted
 * between those already fixed; "final" accepts steeper slopes. */
static bool apply_path(Router *r, int count, int type, bool final)
{
	static float height[PIECE_MAX];
	int i = 0;
	while (i + 1 < count) {
		/* A run of new nodes between two fixed ones (or the ends). */
		int j = i + 1;
		while (j + 1 < count && !r->mask[r->path[j]])
			++j;
		const int a = r->path[i], b = r->path[j];
		const int n = j - i + 1;
		for (int k = 0; k < n; ++k) {
			r->px[k] = node_x(r, r->path[i + k]);
			r->pz[k] = node_z(r, r->path[i + k]);
		}
		const bool fresh = j > i + 1 || !has_edge(r, a, direction(r, a, b));
		if (fresh) {
			float limit = grade_limit[type];
			float badness = profile(r, n, limit, r->mask[a] != 0, r->nodeY[a],
				r->mask[b] != 0, r->nodeY[b]);
			if (badness < 0.0f && final)
				badness = profile(r, n, 0.27f, r->mask[a] != 0, r->nodeY[a],
					r->mask[b] != 0, r->nodeY[b]);
			if (badness < 0.0f || (!final && badness > 26.0f))
				return false;
			for (int k = 0; k < n; ++k)
				height[i + k] = r->py[k];
		}
		i = j;
	}
	/* Nothing may cross: neither an older road nor the path itself. */
	for (int k = 0; k + 1 < count; ++k) {
		const int a = r->path[k], d = direction(r, a, r->path[k + 1]);
		if (has_edge(r, a, d))
			continue;
		if (would_cross(r, a, d))
			return false;
		for (int q = 0; q < k; ++q) {
			const int u = r->path[q], v = r->path[q + 1];
			if ((d & 1) && ((u == a + dirX[d] && v == a + dirZ[d] * r->rn) ||
			    (v == a + dirX[d] && u == a + dirZ[d] * r->rn)))
				return false;
		}
	}
	for (int k = 0; k < count; ++k) {
		const int n = r->path[k];
		if (!r->mask[n])
			r->nodeY[n] = height[k];
	}
	for (int k = 0; k + 1 < count; ++k) {
		const int a = r->path[k], d = direction(r, a, r->path[k + 1]);
		if (!has_edge(r, a, d))
			add_edge(r, a, d, type);
	}
	return true;
}

static bool lay_route(Router *r, int from, int to, int type, uint32_t index)
{
	F3DSWorld *w = r->g->w;
	if (from == to)
		return true;
	for (int attempt = 0; attempt < ATTEMPTS; ++attempt) {
		const int count = search(r, from, to, type,
			hash_seed(r->g->roads, index * 8u + (uint32_t)attempt), attempt);
		if (count >= 2 && apply_path(r, count, type, attempt == ATTEMPTS - 1))
			return true;
		w->routeRetries++;
	}
	return false;
}

/* --------------------------------------------------------------- streets -- */

static bool dry_node(const Router *r, int n)
{
	return !r->blocked[n] && !r->river[n] && r->height[n] >= 1.2f;
}

static void street_edge(Router *r, const F3DSSite *s, int n, int d)
{
	const int m = step_to(r, n, d);
	if (m < 0 || !dry_node(r, n) || !dry_node(r, m) || has_edge(r, n, d) || would_cross(r, n, d) ||
	    !angle_free(r, n, d) || !angle_free(r, m, (d + 4) % DIRS))
		return;
	const float reach = s->radius * 0.80f;
	if (hypotf(node_x(r, n) - s->x, node_z(r, n) - s->z) > reach ||
	    hypotf(node_x(r, m) - s->x, node_z(r, m) - s->z) > reach)
		return;
	const float len = r->cell * (d & 1 ? 1.41421356f : 1.0f);
	const float yn = r->mask[n] ? r->nodeY[n] : s->height;
	const float ym = r->mask[m] ? r->nodeY[m] : s->height;
	if (fabsf(ym - yn) > grade_limit[F3DS_ROAD_STREET] * len ||
	    yn < dry_floor(r->g, node_x(r, n), node_z(r, n)) ||
	    ym < dry_floor(r->g, node_x(r, m), node_z(r, m)))
		return;
	r->nodeY[n] = yn;
	r->nodeY[m] = ym;
	add_edge(r, n, d, F3DS_ROAD_STREET);
}

/* A grid of level streets inside a settlement, square to the lattice or turned
 * by 45 degrees. "spacing" is in lattice cells; a single cross when "lines" is
 * zero. */
static void streets(Router *r, const F3DSSite *s, int spacing, int lines, bool diagonal)
{
	const int centre = node_at(r, s->x, s->z);
	const int cx = centre % r->rn, cz = centre / r->rn;
	const int span = (int)(s->radius / r->cell) + 1;
	for (int j = cz - span; j <= cz + span; ++j)
		for (int i = cx - span; i <= cx + span; ++i) {
			if (i < 1 || j < 1 || i >= r->rn - 1 || j >= r->rn - 1)
				continue;
			const int n = j * r->rn + i;
			const int dx = i - cx, dz = j - cz;
			/* Line numbers of the two families through this node. */
			const int a = diagonal ? dx - dz : dz, b = diagonal ? dx + dz : dx;
			const int period = diagonal ? 2 * spacing : spacing;
			if (a % period == 0 && abs(a / period) <= lines)
				street_edge(r, s, n, diagonal ? 1 : 0);
			if (b % period == 0 && abs(b / period) <= lines)
				street_edge(r, s, n, diagonal ? 3 : 2);
		}
}

/* Nearest dry, open node: route ends must not fall in water. */
static int open_node(const Router *r, float x, float z)
{
	const int n = node_at(r, x, z);
	if (!r->tunnel[n] && (r->mask[n] || (!r->blocked[n] && !r->river[n])))
		return n;
	for (int radius = 1; radius < 40; ++radius)
		for (int dz = -radius; dz <= radius; ++dz)
			for (int dx = -radius; dx <= radius; ++dx) {
				const int i = gen_clampi(n % r->rn + dx, 1, r->rn - 2);
				const int j = gen_clampi(n / r->rn + dz, 1, r->rn - 2);
				const int m = j * r->rn + i;
				if (!r->blocked[m] && !r->river[m] && !r->tunnel[m])
					return m;
			}
	return n;
}

/* A road to the node "goal" from the closest settlements that can be joined to it. */
static bool join_node(Router *r, const int *ring, int ringCount, int goal, float x, float z, int type,
	uint32_t *route, int tries)
{
	const F3DSWorld *w = r->g->w;
	float tried = -1.0f;
	/* Each failed try floods the whole map: only the closest few settlements are tried. */
	for (int attempts = 0; attempts < tries; ++attempts) {
		float best = 1e30f;
		int from = -1;
		for (int k = 0; k < ringCount; ++k) {
			const F3DSSite *o = &w->sites[ring[k]];
			const float d = hypotf(o->x - x, o->z - z);
			/* The site itself is not a way to reach it. */
			if (d > tried && d > 1.0f && d < best) {
				best = d;
				from = ring[k];
			}
		}
		if (from < 0)
			return false;
		tried = best;
		if (lay_route(r, open_node(r, w->sites[from].x, w->sites[from].z), goal, type, (*route)++))
			return true;
	}
	return false;
}

/* A road to (x, z); when that spot is cut off (a rock, an islet), other spots nearby. */
static bool join_site(Router *r, const int *ring, int ringCount, float x, float z, int type,
	uint32_t *route)
{
	const int goal = open_node(r, x, z);
	if (join_node(r, ring, ringCount, goal, x, z, type, route, 8))
		return true;
	for (int step = 3; step <= 12; step += 3)
		for (int d = 0; d < 8; ++d) {
			const int i = gen_clampi(goal % r->rn + dirX[d] * step, 1, r->rn - 2);
			const int j = gen_clampi(goal / r->rn + dirZ[d] * step, 1, r->rn - 2);
			const int m = j * r->rn + i;
			if (r->blocked[m] || r->river[m] || r->tunnel[m] || m == goal)
				continue;
			if (join_node(r, ring, ringCount, m, node_x(r, m), node_z(r, m), type, route, 2))
				return true;
		}
	return false;
}

/* A random spot of wild country for a trail to lead to. */
static int wild_node(Router *r, F3DSRng *rng, float fromX, float fromZ, float minH, float maxH)
{
	const float scale = r->g->scale, edge = r->g->w->half * 0.9f;
	for (int t = 0; t < 400; ++t) {
		const float a = rng_range(rng, 0.0f, 2.0f * F3DS_PI);
		const float d = rng_range(rng, 450.0f, 1300.0f) * clampf(scale, 0.4f, 1.3f);
		const float x = fromX + cosf(a) * d, z = fromZ + sinf(a) * d;
		if (fabsf(x) > edge || fabsf(z) > edge)
			continue;
		const int n = node_at(r, x, z);
		const float h = r->height[n];
		if (!r->blocked[n] && !r->river[n] && !r->mask[n] && h > minH && h < maxH)
			return n;
	}
	return -1;
}

/* Land cut off from the mainland by water (islets in a lake, rocks at sea) is
 * closed to roads: nothing could lead there. */
static void close_islets(Router *r)
{
	int32_t *queue = r->parent;
	memset(r->closed, 0, r->nodes > 0 ? (size_t)r->nodes : 0u);
	int best = -1, bestSize = 0;
	for (int pass = 0; pass < 2; ++pass) {
		for (int s = pass ? best : 0; s >= 0 && s < r->nodes; ++s) {
			if (r->blocked[s] || r->closed[s] > pass)
				continue;
			int head = 0, count = 0;
			queue[count++] = s;
			r->closed[s] = (uint8_t)(pass + 1);
			while (head < count) {
				const int n = queue[head++];
				for (int d = 0; d < DIRS; ++d) {
					const int m = step_to(r, n, d);
					if (m >= 0 && !r->blocked[m] && r->closed[m] <= pass) {
						r->closed[m] = (uint8_t)(pass + 1);
						queue[count++] = m;
					}
				}
			}
			/* The second pass only marks the largest stretch of land. */
			if (pass)
				break;
			if (count > bestSize) {
				bestSize = count;
				best = s;
			}
		}
	}
	for (int n = 0; n < r->nodes; ++n)
		if (r->closed[n] != 2)
			r->blocked[n] = 1;
}

/* Removes every road that cannot be reached from the largest network. */
static void prune(Router *r)
{
	int32_t *queue = r->parent;
	memset(r->closed, 0, r->nodes > 0 ? (size_t)r->nodes : 0u);
	int best = -1, bestSize = 0;
	for (int s = 0; s < r->nodes; ++s) {
		if (!r->mask[s] || r->closed[s])
			continue;
		int head = 0, count = 0;
		queue[count++] = s;
		r->closed[s] = 1;
		while (head < count) {
			const int n = queue[head++];
			for (int d = 0; d < DIRS; ++d) {
				if (!has_edge(r, n, d))
					continue;
				const int m = step_to(r, n, d);
				if (!r->closed[m]) {
					r->closed[m] = 1;
					queue[count++] = m;
				}
			}
		}
		if (count > bestSize) {
			bestSize = count;
			best = s;
		}
	}
	if (best < 0)
		return;
	memset(r->closed, 0, (size_t)r->nodes);
	int head = 0, count = 0;
	queue[count++] = best;
	r->closed[best] = 1;
	while (head < count) {
		const int n = queue[head++];
		for (int d = 0; d < DIRS; ++d) {
			if (!has_edge(r, n, d))
				continue;
			const int m = step_to(r, n, d);
			if (!r->closed[m]) {
				r->closed[m] = 1;
				queue[count++] = m;
			}
		}
	}
	for (int n = 0; n < r->nodes; ++n)
		if (!r->closed[n])
			r->mask[n] = 0;
}

/* --------------------------------------------------------------- stretches -- */

static int arm_count(const Router *r, int n)
{
	return __builtin_popcount(r->mask[n]);
}

/* A junction: three arms or more, or two kinds of road meeting. */
static bool junction_node(const Router *r, int n)
{
	const int arms = arm_count(r, n);
	if (arms >= 3)
		return true;
	if (arms != 2)
		return false;
	int first = -1;
	for (int d = 0; d < DIRS; ++d)
		if (has_edge(r, n, d)) {
			const int type = *edge_type(r, n, d);
			if (first >= 0)
				return type != first;
			first = type;
		}
	return false;
}

/* Half width of the widest arm decides where the arms stop. */
static float setback(const Router *r, int n)
{
	float half = 0.0f;
	for (int d = 0; d < DIRS; ++d)
		if (has_edge(r, n, d))
			half = fmaxf(half, road_half_width(*edge_type(r, n, d)));
	return half + 1.5f;
}

/* Cuts the graph into stretches between junctions and dead ends. Returns the
 * number of chains; their nodes are stored one after the other. */
static int cut_chains(Router *r, Chain *chains, int32_t *list, int listMax)
{
	uint8_t *used = r->closed;   /* directions already walked */
	memset(used, 0, (size_t)r->nodes);
	int count = 0, length = 0;
	/* The widest roads first, so that they are the last to run out of room. */
	for (int type = 0; type < F3DS_ROAD_TYPE_COUNT; ++type)
		for (int loops = 0; loops < 2; ++loops)
			for (int s = 0; s < r->nodes; ++s) {
				if (!r->mask[s] || (!loops && arm_count(r, s) == 2 && !junction_node(r, s) &&
				    r->tunnel[s] != NODE_END))
					continue;
				for (int d = 0; d < DIRS; ++d) {
					if (!has_edge(r, s, d) || ((used[s] >> d) & 1u) || *edge_type(r, s, d) != type)
						continue;
					if (count >= WORLD_ROAD_MAX || length + CHAIN_NODES + 1 > listMax)
						return count;
					Chain *c = &chains[count++];
					c->start = (uint32_t)length;
					c->type = (uint8_t)type;
					c->level = SMOOTHING;
					int n = s, dir = d;
					list[length++] = n;
					for (;;) {
						const int m = step_to(r, n, dir);
						used[n] |= (uint8_t)(1u << dir);
						used[m] |= (uint8_t)(1u << ((dir + 4) % DIRS));
						list[length++] = m;
						n = m;
						/* A tunnel end pins the height of its two stretches. */
						if (n == s || arm_count(r, n) != 2 || junction_node(r, n) ||
						    r->tunnel[n] == NODE_END || length - (int)c->start >= CHAIN_NODES)
							break;
						int next = -1;
						for (int k = 0; k < DIRS; ++k)
							if (has_edge(r, n, k) && !((used[n] >> k) & 1u))
								next = k;
						if (next < 0)
							break;
						dir = next;
					}
					c->count = (uint16_t)(length - (int)c->start);
				}
			}
	return count;
}

/* Corner cutting (Chaikin), keeping both ends. */
static int round_off(float *x, float *z, float *tx, float *tz, int n, int passes)
{
	for (int pass = 0; pass < passes && n >= 3 && n * 2 < PIECE_MAX; ++pass) {
		int m = 0;
		tx[m] = x[0];
		tz[m++] = z[0];
		for (int i = 0; i + 1 < n; ++i) {
			if (i > 0) {
				tx[m] = lerpf(x[i], x[i + 1], 0.25f);
				tz[m++] = lerpf(z[i], z[i + 1], 0.25f);
			}
			if (i + 2 < n) {
				tx[m] = lerpf(x[i], x[i + 1], 0.75f);
				tz[m++] = lerpf(z[i], z[i + 1], 0.75f);
			}
		}
		tx[m] = x[n - 1];
		tz[m++] = z[n - 1];
		memcpy(x, tx, sizeof(float) * (size_t)m);
		memcpy(z, tz, sizeof(float) * (size_t)m);
		n = m;
	}
	return n;
}

static float turn_radius(const float *x, const float *z, int i)
{
	const float ax = x[i] - x[i - 1], az = z[i] - z[i - 1];
	const float bx = x[i + 1] - x[i], bz = z[i + 1] - z[i];
	const float cx = x[i + 1] - x[i - 1], cz = z[i + 1] - z[i - 1];
	const float cross = fabsf(ax * bz - az * bx);
	if (cross < 1e-4f)
		return ax * bx + az * bz >= 0.0f ? 1e6f : 0.0f;
	return hypotf(ax, az) * hypotf(bx, bz) * hypotf(cx, cz) / (2.0f * cross);
}

static float line_length(const float *x, const float *z, int n)
{
	float total = 0.0f;
	for (int i = 0; i + 1 < n; ++i)
		total += hypotf(x[i + 1] - x[i], z[i + 1] - z[i]);
	return total;
}

/* The point "at" metres along a line. */
static void line_point(const float *x, const float *z, int n, float at, float *ox, float *oz)
{
	for (int i = 0; i + 1 < n; ++i) {
		const float len = hypotf(x[i + 1] - x[i], z[i + 1] - z[i]);
		if (at <= len || i + 2 == n) {
			const float u = len > 0.0f ? clampf(at / len, 0.0f, 1.0f) : 0.0f;
			*ox = lerpf(x[i], x[i + 1], u);
			*oz = lerpf(z[i], z[i + 1], u);
			return;
		}
		at -= len;
	}
	*ox = x[0];
	*oz = z[0];
}

/* Whether a node, or any of its neighbours, is sea, lake or river. */
static bool wet_node(const Router *r, int n)
{
	const int x = n % r->rn, z = n / r->rn;
	for (int dz = -1; dz <= 1; ++dz)
		for (int dx = -1; dx <= 1; ++dx) {
			const int i = x + dx, j = z + dz;
			if (i < 0 || j < 0 || i >= r->rn || j >= r->rn)
				return true;
			if (r->blocked[j * r->rn + i] || r->river[j * r->rn + i])
				return true;
		}
	return false;
}

/* Winding mountain roads: a smooth sideways swing along the stretch, wider
 * in the hills, tapering to nothing at the ends, over dry ground only. The
 * swing shrinks with the rounding level so that conflicts can still be
 * relaxed away. Samples from "first" to "last" are moved. */
static void meander(Router *r, const Chain *c, const int32_t *list, int first, int last)
{
	if (c->type > F3DS_ROAD_DIRT || c->type == F3DS_ROAD_STREET || c->level == 0 || last - first < 10)
		return;
	const int32_t *nodes = &list[c->start];
	float high = 0.0f;
	for (int i = 0; i < c->count; ++i) {
		if (r->tunnel[nodes[i]] != NODE_OPEN || wet_node(r, nodes[i]))
			return;
		high += r->height[nodes[i]];
	}
	high /= (float)c->count;
	const float hills = clampf((high - 15.0f) / 60.0f, 0.0f, 1.0f);
	const float amp = (2.5f + 5.5f * hills) * (float)c->level / (float)SMOOTHING;
	const uint32_t key = hash_2d(0x6D65616Eu, (int)nodes[0], (int)nodes[c->count - 1]);
	const float wave = 100.0f + 70.0f * (float)(key & 0xFFFFu) / 65535.0f;
	const float phase = (float)((key >> 16) & 0xFFFFu) / 65535.0f * 2.0f * F3DS_PI;
	const float phase2 = (float)((key * 2654435761u) >> 16) / 65535.0f * 2.0f * F3DS_PI;
	static float side_x[PIECE_MAX], side_z[PIECE_MAX], arc[PIECE_MAX];
	const int n = last - first + 1;
	if (n > PIECE_MAX)
		return;
	for (int i = 0; i < n; ++i) {
		const int a = first + (i > 0 ? i - 1 : 0), b = first + (i + 1 < n ? i + 1 : i);
		const float dx = r->sx[b] - r->sx[a], dz = r->sz[b] - r->sz[a], len = hypotf(dx, dz);
		side_x[i] = len > 0.01f ? -dz / len : 0.0f;
		side_z[i] = len > 0.01f ? dx / len : 0.0f;
		arc[i] = i ? arc[i - 1] + hypotf(r->sx[first + i] - r->sx[first + i - 1], r->sz[first + i] - r->sz[first + i - 1]) : 0.0f;
	}
	const float total = arc[n - 1];
	for (int i = 0; i < n; ++i) {
		const float edge = fminf(arc[i], total - arc[i]);
		const float taper = smoothstepf(edge / 48.0f);
		const float k = 2.0f * F3DS_PI * arc[i] / wave;
		const float swing = amp * taper * (0.78f * sinf(k + phase) + 0.22f * sinf(2.6f * k + phase2));
		r->sx[first + i] += side_x[i] * swing;
		r->sz[first + i] += side_z[i] * swing;
	}
}

/* The rounded, evenly spaced line of a chain in r->sx / r->sz. Junction ends
 * get a sample exactly where the arm stops. */
static int chain_line(Router *r, const Chain *c, const int32_t *list, bool *startsFlat, bool *endsFlat)
{
	const int32_t *nodes = &list[c->start];
	int n = c->count;
	for (int i = 0; i < n; ++i) {
		r->px[i] = node_x(r, nodes[i]);
		r->pz[i] = node_z(r, nodes[i]);
	}
	n = round_off(r->px, r->pz, r->sx, r->sz, n, c->level);
	/* Ease the corners tighter than the limit, leaving both ends alone. */
	for (int pass = 0; pass < 12 * c->level; ++pass) {
		bool tight = false;
		for (int i = 2; i + 2 < n; ++i)
			if (turn_radius(r->px, r->pz, i) < radius_limit[c->type]) {
				r->px[i] = 0.5f * r->px[i] + 0.25f * (r->px[i - 1] + r->px[i + 1]);
				r->pz[i] = 0.5f * r->pz[i] + 0.25f * (r->pz[i - 1] + r->pz[i + 1]);
				tight = true;
			}
		if (!tight)
			break;
	}
	*startsFlat = junction_node(r, nodes[0]);
	*endsFlat = junction_node(r, nodes[c->count - 1]);
	const float total = line_length(r->px, r->pz, n);
	const float a = *startsFlat ? setback(r, nodes[0]) : 0.0f;
	const float b = total - (*endsFlat ? setback(r, nodes[c->count - 1]) : 0.0f);
	int segments = (int)lroundf((b - a) / WORLD_ROAD_SPACING);
	if (segments < 1)
		segments = 1;
	if (segments > PIECE_MAX - 4)
		segments = PIECE_MAX - 4;
	int out = 0;
	if (*startsFlat) {
		r->sx[out] = r->px[0];
		r->sz[out++] = r->pz[0];
	}
	for (int i = 0; i <= segments; ++i, ++out)
		line_point(r->px, r->pz, n, a + (b - a) * i / segments, &r->sx[out], &r->sz[out]);
	if (*endsFlat) {
		r->sx[out] = r->px[n - 1];
		r->sz[out++] = r->pz[n - 1];
	}
	meander(r, c, list, *startsFlat ? 1 : 0, out - 1 - (*endsFlat ? 1 : 0));
	return out;
}

/* Lays every chain out in the sample buffer (positions only). Returns the
 * number of chains that fit. */
static int lay_samples(Router *r, const Chain *chains, int count, const int32_t *list)
{
	F3DSWorld *w = r->g->w;
	w->roadCount = w->sampleCount = 0;
	for (int k = 0; k < count; ++k) {
		bool flatA, flatB;
		const int n = chain_line(r, &chains[k], list, &flatA, &flatB);
		if (w->sampleCount + n > w->sampleMax)
			break;
		F3DSRoad *road = &w->roads[w->roadCount++];
		memset(road, 0, sizeof(*road));
		road->first = (uint16_t)w->sampleCount;
		road->count = (uint16_t)n;
		road->type = chains[k].type;
		for (int i = 0; i < n; ++i) {
			F3DSRoadSample *s = &w->samples[w->sampleCount++];
			memset(s, 0, sizeof(*s));
			s->x = r->sx[i];
			s->z = r->sz[i];
			s->type = chains[k].type;
			if (i == n - 1)
				s->flags = F3DS_SAMPLE_LAST;
			else if ((flatA && i == 0) || (flatB && i == n - 2))
				s->flags = F3DS_SAMPLE_JUNCTION;
		}
	}
	return w->roadCount;
}

#define HASH_CELL 32.0f

/* Squared distance from a point to a segment. */
static float to_segment(float x, float z, const F3DSRoadSample *a, const F3DSRoadSample *b)
{
	const float dx = b->x - a->x, dz = b->z - a->z;
	const float len2 = dx * dx + dz * dz;
	const float u = len2 > 0.0f ? clampf(((x - a->x) * dx + (z - a->z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
	const float ex = x - a->x - dx * u, ez = z - a->z - dz * u;
	return ex * ex + ez * ez;
}

/* Smoothing may bring two stretches too close: those are marked to be rounded
 * less. Returns how many levels were lowered. */
static int relax_conflicts(Router *r, Chain *chains, int count, const int32_t *list)
{
	F3DSWorld *w = r->g->w;
	const int side = (int)(w->size / HASH_CELL) + 1;
	int32_t *head = malloc(sizeof(int32_t) * (size_t)side * side);
	int32_t *next = malloc(sizeof(int32_t) * (size_t)(w->sampleCount + 1));
	uint16_t *owner = malloc(sizeof(uint16_t) * (size_t)(w->sampleCount + 1));
	uint8_t *lower = calloc((size_t)count + 1, 1);
	int changed = -1;
	if (!head || !next || !owner || !lower)
		goto done;
	for (int c = 0; c < side * side; ++c)
		head[c] = -1;
	for (int k = 0; k < count; ++k)
		for (int i = 0; i < w->roads[k].count; ++i) {
			const int s = w->roads[k].first + i;
			owner[s] = (uint16_t)k;
			const F3DSRoadSample *p = &w->samples[s];
			const int cx = gen_clampi((int)((p->x + w->half) / HASH_CELL), 0, side - 1);
			const int cz = gen_clampi((int)((p->z + w->half) / HASH_CELL), 0, side - 1);
			next[s] = head[cz * side + cx];
			head[cz * side + cx] = s;
		}
	for (int s = 0; s + 1 < w->sampleCount; ++s) {
		const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
		if (a->flags & F3DS_SAMPLE_LAST)
			continue;
		const int k = owner[s];
		const float mx = (a->x + b->x) * 0.5f, mz = (a->z + b->z) * 0.5f;
		const int cx = (int)((mx + w->half) / HASH_CELL), cz = (int)((mz + w->half) / HASH_CELL);
		for (int j = cz - 1; j <= cz + 1; ++j)
			for (int i = cx - 1; i <= cx + 1; ++i) {
				if (i < 0 || j < 0 || i >= side || j >= side)
					continue;
				for (int t = head[j * side + i]; t >= 0; t = next[t]) {
					const int o = owner[t];
					if (o == k && abs(t - s) <= 7)
						continue;
					const F3DSRoadSample *p = &w->samples[t];
					const float need = road_half_width(a->type) + road_half_width(p->type) + 1.0f;
					if (to_segment(p->x, p->z, a, b) >= need * need)
						continue;
					/* Roads that share a node naturally meet next to it. */
					const int32_t ends[2] = { list[chains[k].start],
						list[chains[k].start + chains[k].count - 1] };
					const int32_t other[2] = { list[chains[o].start],
						list[chains[o].start + chains[o].count - 1] };
					bool meeting = false;
					for (int u = 0; u < 2 && !meeting; ++u)
						for (int v = 0; v < 2 && !meeting; ++v)
							meeting = ends[u] == other[v] &&
								hypotf(p->x - node_x(r, ends[u]), p->z - node_z(r, ends[u])) < 24.0f;
					if (meeting)
						continue;
					lower[k] = lower[o] = 1;
				}
			}
	}
	changed = 0;
	for (int k = 0; k < count; ++k)
		if (lower[k] && chains[k].level > 0) {
			chains[k].level--;
			++changed;
		}
done:
	free(head);
	free(next);
	free(owner);
	free(lower);
	return changed;
}

/* Heights of every stretch between the fixed heights of its two ends; the
 * parts inside a junction stay level. */
static void profile_roads(Router *r, const Chain *chains, const int32_t *list)
{
	F3DSWorld *w = r->g->w;
	w->roadLength = 0.0f;
	for (int k = 0; k < w->roadCount; ++k) {
		const F3DSRoad *road = &w->roads[k];
		F3DSRoadSample *s = &w->samples[road->first];
		const int32_t a = list[chains[k].start], b = list[chains[k].start + chains[k].count - 1];
		const int first = (s[0].flags & F3DS_SAMPLE_JUNCTION) ? 1 : 0;
		const int last = road->count > 1 && (s[road->count - 2].flags & F3DS_SAMPLE_JUNCTION) ?
			road->count - 2 : road->count - 1;
		const int n = last - first + 1;
		for (int i = 0; i < n; ++i) {
			r->px[i] = s[first + i].x;
			r->pz[i] = s[first + i].z;
		}
		const float ya = r->nodeY[a], yb = r->nodeY[b];
		/* Steeper only when the two ends leave no choice. */
		float limit = grade_limit[road->type];
		while (n >= 2 && profile(r, n, limit, true, ya, true, yb) < 0.0f && limit < 0.34f)
			limit += 0.02f;
		for (int i = 0; i < road->count; ++i) {
			if (i < first)
				s[i].y = ya;
			else if (i > last)
				s[i].y = yb;
			else if (n >= 2)
				s[i].y = r->py[i - first];
			else
				s[i].y = ya;
			float minimum;
			natural_height(r->g, s[i].x, s[i].z, &minimum);
			if (minimum > 1.2f)
				s[i].flags |= F3DS_SAMPLE_BRIDGE;
			if (i)
				w->roadLength += hypotf(s[i].x - s[i - 1].x, s[i].z - s[i - 1].z);
		}
	}
}

/* The flat areas where stretches meet, listed sector by sector. */
static bool list_junctions(Router *r, const Chain *chains, const int32_t *list)
{
	F3DSWorld *w = r->g->w;
	/* "parent" is free now: junction number of each node. */
	int32_t *number = r->parent;
	int found = 0;
	memset(w->sectorJunctions, 0, sizeof(w->sectorJunctions));
	const int sectors = w->sectors;
	for (int n = 0; n < r->nodes; ++n) {
		number[n] = -1;
		if (r->mask[n] && junction_node(r, n) && found < UINT16_MAX) {
			const int sx = gen_clampi((int)((node_x(r, n) + w->half) / WORLD_SECTOR), 0, sectors - 1);
			const int sz = gen_clampi((int)((node_z(r, n) + w->half) / WORLD_SECTOR), 0, sectors - 1);
			w->sectorJunctions[sz * sectors + sx]++;
			++found;
		}
	}
	w->junctionCount = found;
	w->junctions = calloc(found ? (size_t)found : 1u, sizeof(F3DSJunction));
	if (!w->junctions)
		return false;
	uint32_t total = 0;
	for (int c = 0; c < sectors * sectors; ++c) {
		total += w->sectorJunctions[c];
		w->sectorJunctions[c] = (uint16_t)total;
	}
	w->sectorJunctions[sectors * sectors] = (uint16_t)total;
	for (int n = r->nodes - 1, left = found; n >= 0 && left > 0; --n) {
		if (!r->mask[n] || !junction_node(r, n))
			continue;
		const int sx = gen_clampi((int)((node_x(r, n) + w->half) / WORLD_SECTOR), 0, sectors - 1);
		const int sz = gen_clampi((int)((node_z(r, n) + w->half) / WORLD_SECTOR), 0, sectors - 1);
		const int at = --w->sectorJunctions[sz * sectors + sx];
		F3DSJunction *j = &w->junctions[at];
		j->x = node_x(r, n);
		j->z = node_z(r, n);
		j->y = r->nodeY[n];
		number[n] = at;
		--left;
	}
	for (int k = 0; k < w->roadCount; ++k) {
		const F3DSRoad *road = &w->roads[k];
		const int32_t ends[2] = { list[chains[k].start], list[chains[k].start + chains[k].count - 1] };
		for (int e = 0; e < 2; ++e) {
			if (number[ends[e]] < 0 || road->count < 2)
				continue;
			F3DSJunction *j = &w->junctions[number[ends[e]]];
			if (j->arms < WORLD_JUNCTION_ARMS)
				j->arm[j->arms++] = (uint16_t)(e ? road->first + road->count - 2 : road->first + 1);
		}
	}
	return true;
}

static void classify(F3DSWorld *w)
{
	for (int k = 0; k < w->roadCount; ++k) {
		const F3DSRoad *road = &w->roads[k];
		static float x[PIECE_MAX], z[PIECE_MAX];
		for (int i = 0; i < road->count; ++i) {
			x[i] = w->samples[road->first + i].x;
			z[i] = w->samples[road->first + i].z;
		}
		for (int i = 0; i < road->count; ++i) {
			F3DSRoadSample *s = &w->samples[road->first + i];
			const int a = i > 2 ? i - 2 : 0, b = i + 2 < road->count ? i + 2 : road->count - 1;
			const float run = hypotf(x[b] - x[a], z[b] - z[a]);
			const float grade = run > 1.0f ?
				fabsf(w->samples[road->first + b].y - w->samples[road->first + a].y) / run : 0.0f;
			int bends = 0;
			for (int j = i - 6; j <= i + 6; ++j)
				if (j > 0 && j + 1 < road->count && turn_radius(x, z, j) < 55.0f)
					++bends;
			if (road->type == F3DS_ROAD_DIRT || road->type == F3DS_ROAD_HIDDEN)
				s->use = F3DS_USE_RALLY;
			else if (road->type != F3DS_ROAD_STREET && bends >= 4)
				s->use = F3DS_USE_DRIFT;
			else if (road->type != F3DS_ROAD_STREET && (grade > 0.065f || s->y > 120.0f * w->relief))
				s->use = F3DS_USE_MOUNTAIN;
			else
				s->use = F3DS_USE_ROUTE;
		}
	}
}

/* --------------------------------------------------------------- tunnels -- */

typedef struct {
	int32_t start;
	uint8_t d, edges;
	float score;
} Bore;

/* Ground above a road at height y, lowest across the width of a vault. */
static float cover_at(const F3DSGen *g, float x, float z, float dx, float dz, float y)
{
	float least = 1e9f;
	for (int k = -2; k <= 2; ++k)
		least = fminf(least, gen_height_at(g, x - dz * 4.0f * k, z + dx * 4.0f * k) - y);
	return least;
}

/* How good a straight line from node "start" would be: the length that would
 * run under the ground, or a negative value. */
static float bore_score(const Router *r, int start, int d, int edges, float *ya, float *yb)
{
	int end = start;
	for (int k = 0; k < edges; ++k)
		end = step_to(r, end, d);
	const float ax = node_x(r, start), az = node_z(r, start);
	const float bx = node_x(r, end), bz = node_z(r, end);
	const float length = hypotf(bx - ax, bz - az);
	float minimum;
	*ya = natural_height(r->g, ax, az, &minimum);
	*yb = natural_height(r->g, bx, bz, &minimum);
	if (fabsf(*yb - *ya) > TUNNEL_GRADE * length)
		return -1.0f;
	const float dx = (bx - ax) / length, dz = (bz - az) / length;
	/* The first and last edges are approaches; portals stay clear of them. */
	const float margin = length / edges + 24.0f;
	float best = 0.0f, run = 0.0f;
	for (float s = 0.0f; s <= length; s += 8.0f) {
		const float x = ax + dx * s, z = az + dz * s, y = lerpf(*ya, *yb, s / length);
		const float centre = gen_height_at(r->g, x, z) - y;
		const bool covered = s >= margin && s <= length - margin && centre >= COVER_NEED(r->g) &&
			cover_at(r->g, x, z, dx, dz, y) >= COVER_NEED(r->g);
		run = covered ? run + 8.0f : 0.0f;
		best = fmaxf(best, run);
		/* No canyon and no high embankment in the open. */
		if (!covered && (centre < -5.0f || (centre > 13.0f &&
		    (s < margin || s > length - margin))))
			return -1.0f;
		if (y < dry_floor(r->g, x, z) + 0.5f)
			return -1.0f;
	}
	if (best < TUNNEL_SHORTEST)
		return -1.0f;
	return fminf(best, 320.0f) - 2.0f * fabsf(*yb - *ya) - 0.1f * length;
}

static bool bore_node(const Router *r, int n)
{
	return n >= 0 && !r->blocked[n] && !r->river[n] && !r->mask[n] && !r->tunnel[n];
}

/* Straight lines worth a tunnel, the best ones kept. */
static int bore_candidates(const Router *r, Bore *list)
{
	const F3DSWorld *w = r->g->w;
	int count = 0, poorest = 0;
	float worst = 0.0f;
	for (int j = 1; j < r->rn - 1; j += 2)
		for (int i = 1; i < r->rn - 1; i += 2) {
			const int start = j * r->rn + i;
			if (!bore_node(r, start) || r->height[start] < 2.0f)
				continue;
			for (int d = 0; d < DIRS / 2; ++d) {
				int nodes[TUNNEL_EDGES_MAX + 1];
				nodes[0] = start;
				for (int edges = 1; edges <= TUNNEL_EDGES_MAX; ++edges) {
					const int m = step_to(r, nodes[edges - 1], d);
					if (!bore_node(r, m))
						break;
					nodes[edges] = m;
					if (edges < TUNNEL_EDGES_MIN || r->height[m] < 2.0f)
						continue;
					/* A quick look at the nodes before the careful one. */
					const float y0 = r->height[start], y1 = r->height[m];
					bool hill = false;
					for (int k = 2, run = 0; k + 1 < edges && !hill; ++k) {
						run = r->height[nodes[k]] - lerpf(y0, y1, (float)k / edges) >
							COVER_NEED(r->g) ? run + 1 : 0;
						hill = run >= 2;
					}
					if (!hill)
						continue;
					float ya, yb;
					const float score = bore_score(r, start, d, edges, &ya, &yb);
					if (score < 0.0f || (count == TUNNEL_CANDIDATES && score <= worst))
						continue;
					bool nearSite = false;
					for (int k = 0; k < w->siteCount && !nearSite; ++k) {
						const F3DSSite *s = &w->sites[k];
						for (int q = 0; q <= edges && !nearSite; ++q) {
							const float ex = node_x(r, nodes[q]) - s->x;
							const float ez = node_z(r, nodes[q]) - s->z;
							nearSite = ex * ex + ez * ez <
								(s->radius + 48.0f) * (s->radius + 48.0f);
						}
					}
					if (nearSite)
						continue;
					int at = count;
					if (count == TUNNEL_CANDIDATES) {
						/* Replace the poorest one kept. */
						at = poorest;
					} else {
						++count;
					}
					list[at] = (Bore){ start, (uint8_t)d, (uint8_t)edges, score };
					if (count == TUNNEL_CANDIDATES) {
						poorest = 0;
						for (int k = 1; k < count; ++k)
							if (list[k].score < list[poorest].score)
								poorest = k;
						worst = list[poorest].score;
					}
				}
			}
		}
	return count;
}

/* Lays one line and connects both of its ends to the network, or leaves
 * everything as it was. "saved" holds a byte per node. */
static bool bore(Router *r, const Bore *b, const int *ring, int ringCount, uint32_t *route,
	uint8_t *saved)
{
	F3DSGen *g = r->g;
	int nodes[TUNNEL_EDGES_MAX + 1];
	nodes[0] = b->start;
	for (int k = 1; k <= b->edges; ++k)
		nodes[k] = step_to(r, nodes[k - 1], b->d);
	/* The line may have been spoilt by the roads of an earlier tunnel. */
	for (int k = 0; k <= b->edges; ++k) {
		if (!bore_node(r, nodes[k]) ||
		    (k < b->edges && would_cross(r, nodes[k], b->d)))
			return false;
		for (int d = 0; d < DIRS && k > 0 && k < b->edges; ++d) {
			const int m = step_to(r, nodes[k], d);
			if (m >= 0 && r->mask[m])
				return false;
		}
	}
	float ya, yb;
	if (bore_score(r, b->start, b->d, b->edges, &ya, &yb) < 0.0f)
		return false;
	memcpy(saved, r->mask, (size_t)r->nodes);
	const int a = nodes[0], z = nodes[b->edges];
	g->lines[g->lineCount++] = (F3DSTunnelLine){ node_x(r, a), node_z(r, a), ya,
		node_x(r, z), node_z(r, z), yb };
	for (int k = 0; k <= b->edges; ++k) {
		r->nodeY[nodes[k]] = lerpf(ya, yb, (float)k / b->edges);
		if (k > 0 && k < b->edges)
			r->tunnel[nodes[k]] = NODE_BUILDING;
	}
	for (int k = 0; k < b->edges; ++k)
		add_edge(r, nodes[k], b->d, F3DS_ROAD_SECONDARY);
	const bool joined =
		join_site(r, ring, ringCount, node_x(r, a), node_z(r, a), F3DS_ROAD_SECONDARY, route) &&
		join_site(r, ring, ringCount, node_x(r, z), node_z(r, z), F3DS_ROAD_SECONDARY, route);
	/* join_site may succeed without a road when the end is the settlement
	 * itself; sites are kept away, so each end now has a second arm. */
	const bool ok = joined && __builtin_popcount(r->mask[a]) >= 2 &&
		__builtin_popcount(r->mask[z]) >= 2;
	for (int k = 1; k < b->edges; ++k)
		r->tunnel[nodes[k]] = !ok ? NODE_OPEN :
			k == 1 || k == b->edges - 1 ? NODE_END : NODE_BORED;
	if (!ok) {
		memcpy(r->mask, saved, (size_t)r->nodes);
		--g->lineCount;
	}
	return ok;
}

static void tunnels(Router *r, const int *ring, int ringCount, uint32_t *route)
{
	const F3DSWorld *w = r->g->w;
	if (ringCount < 1)
		return;
	Bore *list = malloc(sizeof(Bore) * TUNNEL_CANDIDATES);
	uint8_t *saved = malloc((size_t)r->nodes);
	int count = list && saved ? bore_candidates(r, list) : 0;
	const int wanted = gen_clampi(1 + w->km / 4, 1, WORLD_TUNNEL_MAX);
	const float spacing = clampf(900.0f * r->g->scale, 350.0f, 900.0f);
	/* Best first. */
	while (count > 0 && r->g->lineCount < wanted) {
		int best = 0;
		for (int k = 1; k < count; ++k)
			if (list[k].score > list[best].score)
				best = k;
		const Bore b = list[best];
		list[best] = list[--count];
		const float half = b.edges * 0.5f * r->cell * (b.d & 1 ? 1.41421356f : 1.0f);
		const float length = hypotf((float)dirX[b.d], (float)dirZ[b.d]);
		const float x = node_x(r, b.start) + dirX[b.d] / length * half;
		const float z = node_z(r, b.start) + dirZ[b.d] / length * half;
		bool crowded = false;
		for (int k = 0; k < r->g->lineCount; ++k) {
			const F3DSTunnelLine *l = &r->g->lines[k];
			crowded |= hypotf((l->ax + l->bx) * 0.5f - x, (l->az + l->bz) * 0.5f - z) < spacing;
		}
		if (!crowded)
			bore(r, &b, ring, ringCount, route, saved);
	}
	free(list);
	free(saved);
}

/* Whether a sample of a finished profile can be part of the bored stretch of a
 * line. */
static bool bored_sample(const F3DSGen *g, const F3DSTunnelLine *l, const F3DSRoadSample *p)
{
	const float dx = l->bx - l->ax, dz = l->bz - l->az;
	const float length = hypotf(dx, dz);
	const float s = ((p->x - l->ax) * dx + (p->z - l->az) * dz) / length;
	const float across = ((p->z - l->az) * dx - (p->x - l->ax) * dz) / length;
	const float inset = 48.0f + (g->w->stride > 1 ? 1.5f * g->w->cell : 0.0f);
	return s > inset && s < length - inset && fabsf(across) < 0.5f &&
		!(p->flags & (F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_JUNCTION)) &&
		cover_at(g, p->x, p->z, dx / length, dz / length, p->y) >= COVER_NEED(g);
}

/* The longest covered stretch of each line becomes a tunnel. */
static void flag_tunnels(Router *r)
{
	F3DSGen *g = r->g;
	F3DSWorld *w = g->w;
	w->tunnelCount = 0;
	for (int n = 0; n < g->lineCount; ++n) {
		int first = 0, segments = 0;
		for (int k = 0; k < w->roadCount; ++k) {
			const F3DSRoad *road = &w->roads[k];
			int run = 0;
			for (int i = 0; i < road->count; ++i) {
				if (!bored_sample(g, &g->lines[n], &w->samples[road->first + i])) {
					run = 0;
					continue;
				}
				if (run++ > segments) {
					segments = run - 1;
					first = road->first + i - segments;
				}
			}
		}
		if (segments * WORLD_ROAD_SPACING < TUNNEL_SHORTEST - WORLD_ROAD_SPACING)
			continue;
		F3DSTunnel *t = &w->tunnels[w->tunnelCount++];
		memset(t, 0, sizeof(*t));
		t->first = (uint16_t)first;
		t->last = (uint16_t)(first + segments);
		for (int s = t->first; s < t->last; ++s)
			w->samples[s].flags |= F3DS_SAMPLE_TUNNEL;
	}
}

/* -------------------------------------------------------------- pipeline -- */

static void lay_network(Router *r)
{
	F3DSGen *g = r->g;
	F3DSWorld *w = g->w;

	/* 1. Town and village streets: the later roads merge into them. */
	F3DSRng rng = rng_make(hash_seed(g->roads, 5000));
	int ring[WORLD_SITE_MAX], ringCount = 0;
	for (int i = 0; i < w->siteCount; ++i) {
		const F3DSSite *s = &w->sites[i];
		const bool diagonal = rng_float(&rng) < 0.35f;
		if (s->kind == F3DS_SITE_CITY)
			streets(r, s, 2, (int)(s->radius * 0.8f / (2.0f * r->cell)), diagonal);
		else if (s->kind == F3DS_SITE_INDUSTRY)
			streets(r, s, 3, 1, diagonal);
		else if (s->kind == F3DS_SITE_VILLAGE)
			streets(r, s, 3, 0, diagonal);
		else
			continue;
		/* Settlements in the order of their bearing from the middle. */
		const float a = atan2f(s->z, s->x);
		int k = ringCount++;
		while (k > 0 && atan2f(w->sites[ring[k - 1]].z, w->sites[ring[k - 1]].x) > a) {
			ring[k] = ring[k - 1];
			--k;
		}
		ring[k] = i;
	}

	/* 2. The main road, a ring through every settlement. A single village on
	 * a tiny island still gets a loop through wild country. */
	uint32_t route = 0;
	for (int i = 0; i < ringCount && ringCount > 1; ++i) {
		const F3DSSite *a = &w->sites[ring[i]], *b = &w->sites[ring[(i + 1) % ringCount]];
		if (!lay_route(r, open_node(r, a->x, a->z), open_node(r, b->x, b->z), F3DS_ROAD_MAIN, route++) &&
		    !join_site(r, ring, ringCount, b->x, b->z, F3DS_ROAD_MAIN, &route))
			w->routeFailures++;
		gen_report(g, 50 + i * 14 / ringCount, "Route principale");
	}

	/* 3. Tunnels through the hills, joined to the settlements. */
	gen_report(g, 64, "Tunnels");
	tunnels(r, ring, ringCount, &route);

	/* 3b. Motorways: every big city after the first is joined to the nearest
	 * of the earlier ones by a four-lane road of its own, when there are
	 * several (large islands). */
	{
		int cities[8], cityCount = 0;
		for (int i = 0; i < w->siteCount && cityCount < 8; ++i)
			if (w->sites[i].kind == F3DS_SITE_CITY)
				cities[cityCount++] = i;
		for (int k = 1; k < cityCount; ++k) {
			const F3DSSite *b = &w->sites[cities[k]];
			int best = 0;
			float bestD = 1e30f;
			for (int j = 0; j < k; ++j) {
				const F3DSSite *a = &w->sites[cities[j]];
				const float d = hypotf(a->x - b->x, a->z - b->z);
				if (d < bestD) {
					bestD = d;
					best = j;
				}
			}
			const F3DSSite *a = &w->sites[cities[best]];
			if (!lay_route(r, open_node(r, a->x, a->z), open_node(r, b->x, b->z), F3DS_ROAD_HIGHWAY, route++))
				w->routeFailures++;
			gen_report(g, 65, "Autoroutes");
		}
	}

	/* 4. Secondary roads: points of interest and a mountain crossing. */
	const F3DSSite *view = NULL;
	for (int i = 0; i < w->siteCount; ++i)
		if (w->sites[i].kind == F3DS_SITE_VIEWPOINT)
			view = &w->sites[i];
	for (int i = 0; i < w->siteCount; ++i) {
		const F3DSSite *s = &w->sites[i];
		if (s->kind != F3DS_SITE_VIEWPOINT && s->kind != F3DS_SITE_LIGHTHOUSE &&
		    s->kind != F3DS_SITE_HARBOUR && s->kind != F3DS_SITE_BEACH &&
		    s->kind != F3DS_SITE_LAKE)
			continue;
		/* Roads to the sea sites keep to the cliffs above the water: corniches. */
		r->scenic = s->kind == F3DS_SITE_HARBOUR || s->kind == F3DS_SITE_LIGHTHOUSE ||
			s->kind == F3DS_SITE_BEACH ? 1 : 0;
		if (!join_site(r, ring, ringCount, s->x, s->z, F3DS_ROAD_SECONDARY, &route))
			w->routeFailures++;
		r->scenic = 0;
		gen_report(g, 66, "Routes secondaires");
	}
	if (view && ringCount > 2) {
		/* From the viewpoint down to a settlement on the far side. */
		float best = -1e30f;
		int far = ring[0];
		const F3DSSite *city = &w->sites[0];
		for (int k = 0; k < ringCount; ++k) {
			const F3DSSite *o = &w->sites[ring[k]];
			const float d = hypotf(o->x - city->x, o->z - city->z);
			const float dv = hypotf(o->x - view->x, o->z - view->z);
			if (d - dv * 0.5f > best) {
				best = d - dv * 0.5f;
				far = ring[k];
			}
		}
		r->scenic = 0;
		lay_route(r, open_node(r, view->x, view->z),
			open_node(r, w->sites[far].x, w->sites[far].z), F3DS_ROAD_SECONDARY, route++);
		r->scenic = 0;
	}
	gen_report(g, 70, "Pistes de rallye");

	/* 5. Dirt trails into the wild, looping back where possible. */
	int trails = 0;
	const int wanted = gen_clampi(w->km - 1, 1, 9) + (w->km > WORLD_STRIDE_KM ? (w->km - WORLD_STRIDE_KM) / 2 : 0);
	for (int k = 0; k < ringCount * 2 && trails < wanted && ringCount > 0; ++k) {
		const F3DSSite *s = &w->sites[ring[k % ringCount]];
		if (s->kind != F3DS_SITE_VILLAGE)
			continue;
		const int target = wild_node(r, &rng, s->x, s->z, 8.0f, 260.0f * w->relief);
		if (target < 0)
			continue;
		if (lay_route(r, open_node(r, s->x, s->z), target, F3DS_ROAD_DIRT, route++)) {
			++trails;
			const F3DSSite *next = &w->sites[ring[(k + 1) % ringCount]];
			lay_route(r, target, open_node(r, next->x, next->z), F3DS_ROAD_DIRT, route++);
			if (trails == 1 && w->siteCount < WORLD_SITE_MAX) {
				F3DSSite *t = &w->sites[w->siteCount++];
				memset(t, 0, sizeof(*t));
				t->kind = F3DS_SITE_TRAIL;
				t->x = node_x(r, target);
				t->z = node_z(r, target);
				t->radius = 20.0f;
				t->height = r->height[target];
				strcpy(t->name, "Piste Inoshishi");
			}
		}
	}

	/* 6. Hidden narrow passages: shortcuts through wild country between two
	 * existing roads. */
	const float reach = clampf(g->scale, 0.4f, 1.3f);
	for (int i = 0, made = 0; i < 200 && made < 3 + (w->km > WORLD_STRIDE_KM ? (w->km - WORLD_STRIDE_KM) / 3 : 0); ++i) {
		const int a = rng_int(&rng, r->nodes), b = rng_int(&rng, r->nodes);
		int from = -1, to = -1;
		/* The next road nodes after two random places. */
		for (int k = 0; k < r->nodes && from < 0; ++k)
			if (r->mask[(a + k) % r->nodes] && !r->tunnel[(a + k) % r->nodes])
				from = (a + k) % r->nodes;
		for (int k = 0; k < r->nodes && to < 0; ++k)
			if (r->mask[(b + k) % r->nodes] && !r->tunnel[(b + k) % r->nodes])
				to = (b + k) % r->nodes;
		if (from < 0 || to < 0)
			break;
		const float d = hypotf(node_x(r, from) - node_x(r, to), node_z(r, from) - node_z(r, to));
		if (d < 450.0f * reach || d > 1400.0f * reach)
			continue;
		const int count = search(r, from, to, F3DS_ROAD_HIDDEN, hash_seed(g->roads, 9000u + (uint32_t)i), 0);
		if (count >= 2 && apply_path(r, count, F3DS_ROAD_HIDDEN, false))
			++made;
	}
}

bool gen_roads(F3DSGen *g)
{
	F3DSWorld *w = g->w;
	Router r;
	memset(&r, 0, sizeof(r));
	r.g = g;
	r.cell = RCELL * (w->stride >= 3 ? 2.0f : 1.0f);
	r.rn = (int)(w->size / r.cell) + 1;
	r.nodes = r.rn * r.rn;
	r.heapCapacity = r.nodes * 3;
	const size_t n = (size_t)r.nodes;
	r.height = malloc(sizeof(float) * n);
	r.nodeY = malloc(sizeof(float) * n);
	r.cost = malloc(sizeof(float) * n);
	r.anchor = malloc(sizeof(float) * n);
	r.run = malloc(sizeof(float) * n);
	r.parent = malloc(sizeof(int32_t) * n);
	r.blocked = malloc(n);
	r.river = malloc(n);
	r.mask = calloc(n, 1);
	r.types = calloc(n, 4);
	r.from = malloc(n);
	r.closed = malloc(n);
	r.tunnel = calloc(n, 1);
	r.heap = malloc(sizeof(Item) * (size_t)r.heapCapacity);
	r.path = malloc(sizeof(int32_t) * PIECE_MAX);
	r.px = malloc(sizeof(float) * PIECE_MAX * 5);
	Chain *chains = NULL;
	int32_t *list = NULL;
	bool ok = r.height && r.nodeY && r.cost && r.anchor && r.run && r.parent && r.blocked &&
		r.river && r.mask && r.types && r.from && r.closed && r.tunnel && r.heap && r.path && r.px;
	if (!ok)
		goto done;
	r.pz = r.px + PIECE_MAX;
	r.py = r.pz + PIECE_MAX;
	r.sx = r.py + PIECE_MAX;
	r.sz = r.sx + PIECE_MAX;

	for (int i = 0; i < r.nodes; ++i) {
		const float x = node_x(&r, i), z = node_z(&r, i);
		const int c = gen_bindex(g, x, z);
		r.height[i] = gen_height_at(g, x, z);
		r.blocked[i] = r.height[i] < 0.9f || (g->wet[c] & GEN_WET_LAKE) != 0;
		r.river[i] = (g->wet[c] & GEN_WET_RIVER) != 0;
		/* Water within a junction's reach (a biome cell around the node)
		 * keeps junctions away too: their flat run cannot dodge it. */
		for (int k = 0; k < 9 && !r.river[i]; ++k)
			r.river[i] = water_near(g, x + (float)(k % 3 - 1) * g->w->biomeCell,
				z + (float)(k / 3 - 1) * g->w->biomeCell) != WORLD_DRY;
		r.nodeY[i] = 0.0f;
	}
	close_islets(&r);
	w->routeRetries = w->routeFailures = 0;
	g->lineCount = 0;
	lay_network(&r);
	prune(&r);

	/* The search buffers are no longer needed. */
	free(r.cost);
	free(r.anchor);
	free(r.heap);
	r.cost = r.anchor = NULL;
	r.heap = NULL;
	{
		/* Every edge appears once in a chain, plus one node per chain. */
		int edges = 0;
		for (int i = 0; i < r.nodes; ++i)
			edges += __builtin_popcount(r.mask[i]);
		const int listMax = edges / 2 + WORLD_ROAD_MAX + CHAIN_NODES + 2;
		chains = malloc(sizeof(Chain) * WORLD_ROAD_MAX);
		list = malloc(sizeof(int32_t) * (size_t)listMax);
		ok = chains && list;
		if (!ok)
			goto done;
		int count = cut_chains(&r, chains, list, listMax);
		for (int round = 0; round <= SMOOTHING; ++round) {
			count = lay_samples(&r, chains, count, list);
			const int changed = relax_conflicts(&r, chains, count, list);
			if (changed < 0) {
				ok = false;
				goto done;
			}
			if (!changed)
				break;
		}
		count = lay_samples(&r, chains, count, list);
		profile_roads(&r, chains, list);
		flag_tunnels(&r);
		ok = list_junctions(&r, chains, list);
		if (ok)
			classify(w);
	}
done:
	free(chains);
	free(list);
	free(r.height);
	free(r.nodeY);
	free(r.cost);
	free(r.anchor);
	free(r.run);
	free(r.parent);
	free(r.blocked);
	free(r.river);
	free(r.mask);
	free(r.types);
	free(r.from);
	free(r.closed);
	free(r.tunnel);
	free(r.heap);
	free(r.path);
	free(r.px);
	return ok;
}

/* ----------------------------------------------------------------- index -- */

/* Cells covered by a segment, with the margin used by every query. */
static void segment_cells(const F3DSWorld *w, const F3DSRoadSample *a, const F3DSRoadSample *b,
	int *i0, int *i1, int *j0, int *j1)
{
	const float m = road_half_width(a->type) + 30.0f;
	const int top = w->roadCells - 1;
	*i0 = gen_clampi((int)((fminf(a->x, b->x) - m + w->half) / WORLD_ROAD_CELL), 0, top);
	*i1 = gen_clampi((int)((fmaxf(a->x, b->x) + m + w->half) / WORLD_ROAD_CELL), 0, top);
	*j0 = gen_clampi((int)((fminf(a->z, b->z) - m + w->half) / WORLD_ROAD_CELL), 0, top);
	*j1 = gen_clampi((int)((fmaxf(a->z, b->z) + m + w->half) / WORLD_ROAD_CELL), 0, top);
}

bool gen_road_index(F3DSGen *g)
{
	F3DSWorld *w = g->w;
	const int cells = w->roadCells * w->roadCells;
	w->cellStart = calloc((size_t)cells + 1, sizeof(uint32_t));
	if (!w->cellStart)
		return false;
	for (int pass = 0; pass < 2; ++pass) {
		for (int s = 0; s + 1 < w->sampleCount; ++s) {
			if (w->samples[s].flags & F3DS_SAMPLE_LAST)
				continue;
			int i0, i1, j0, j1;
			segment_cells(w, &w->samples[s], &w->samples[s + 1], &i0, &i1, &j0, &j1);
			for (int j = j0; j <= j1; ++j)
				for (int i = i0; i <= i1; ++i) {
					uint32_t *slot = &w->cellStart[j * w->roadCells + i];
					if (pass == 0)
						(*slot)++;
					else
						w->cellItems[--(*slot)] = (uint16_t)s;
				}
		}
		if (pass == 0) {
			/* Running ends; filling backwards turns them into starts. */
			uint32_t total = 0;
			for (int c = 0; c < cells; ++c) {
				total += w->cellStart[c];
				w->cellStart[c] = total;
			}
			w->cellStart[cells] = total;
			w->itemCount = total;
			w->cellItems = malloc(sizeof(uint16_t) * (total ? total : 1));
			if (!w->cellItems)
				return false;
		}
	}
	return true;
}

/* ------------------------------------------------------------ earthworks -- */

/* Cut and fill the ground so that it meets every road from below. Scratch
 * grids are kept in fixed point and cover one band of rows at a time: the
 * console has little memory to spare. */
#define NO_CORE 255u
#define BAND 192

/* How far beside a tunnel the hill is left untouched. */
#define BORED_SIDE 14.0f

/* Whether a ground vertex lies over a tunnel: nothing may dig there. */
static bool over_tunnel(const F3DSWorld *w, float x, float z)
{
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSRoadSample *a = &w->samples[w->tunnels[i].first];
		const F3DSRoadSample *b = &w->samples[w->tunnels[i].last];
		const float dx = b->x - a->x, dz = b->z - a->z;
		const float length = hypotf(dx, dz);
		const float s = ((x - a->x) * dx + (z - a->z) * dz) / length;
		const float l = ((z - a->z) * dx - (x - a->x) * dz) / length;
		if (s > 0.5f && s < length - 0.5f && fabsf(l) < BORED_SIDE)
			return true;
	}
	return false;
}

/* Grid vertices within "reach" of a segment, restricted to rows j0..j1. */
static bool segment_box(const F3DSWorld *w, const F3DSRoadSample *a, const F3DSRoadSample *b,
	float reach, int *i0, int *i1, int *j0, int *j1)
{
	const int lo = *j0, hi = *j1, top = w->n - 1;
	*i0 = gen_clampi((int)((fminf(a->x, b->x) - reach + w->half) / w->cell), 0, top);
	*i1 = gen_clampi((int)((fmaxf(a->x, b->x) + reach + w->half) / w->cell) + 1, 0, top);
	*j0 = gen_clampi((int)((fminf(a->z, b->z) - reach + w->half) / w->cell), 0, top);
	*j1 = gen_clampi((int)((fmaxf(a->z, b->z) + reach + w->half) / w->cell) + 1, 0, top);
	if (*j0 < lo) *j0 = lo;
	if (*j1 > hi) *j1 = hi;
	return *j0 <= *j1;
}


/* The ground is a grid of 8 m cells and each vertex was set from the road beside
 * it, so on a steep road the triangles between vertices could lie 0.5 m or more
 * under the pavement (a slab standing on the hill with a step at its edge).
 * Here the surface itself is made to meet the road: points across the road are
 * compared with the interpolated ground and the error is shared between the
 * three vertices of their triangle (Kaczmarz), a few times over. */
static void fit_ground_to_roads(F3DSGen *g)
{
	const F3DSWorld *w = g->w;
	const int n = w->n;
	float *start = malloc(sizeof(float) * (size_t)n * n);
	if (!start)
		return;
	memcpy(start, g->h, sizeof(float) * (size_t)n * n);
	for (int pass = 0; pass < 10; ++pass)
		for (int s = 0; s + 1 < w->sampleCount; ++s) {
			const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
			if ((a->flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_TUNNEL)) ||
			    ((a->flags & b->flags) & F3DS_SAMPLE_BRIDGE))
				continue;
			const float dx = b->x - a->x, dz = b->z - a->z;
			const float len = hypotf(dx, dz);
			if (len < 0.01f)
				continue;
			const float nx = -dz / len, nz = dx / len;
			const float half = road_half_width(a->type);
			const int steps = (int)(len / 3.0f) + 1;
			for (int k = 0; k <= steps; ++k) {
				const float u = (float)k / steps;
				for (int side = -2; side <= 2; ++side) {
					const float off = half * 0.45f * side;
					const float x = a->x + dx * u + nx * off, z = a->z + dz * u + nz * off;
					if (over_tunnel(w, x, z))
						continue;
					const float fx = clampf((x + w->half) / w->cell, 0.0f, n - 1.001f);
					const float fz = clampf((z + w->half) / w->cell, 0.0f, n - 1.001f);
					const int i = (int)fx, j = (int)fz;
					const float cu = fx - i, cv = fz - j;
					size_t v[3];
					float wt[3];
					if (cu > cv) {
						v[0] = (size_t)j * n + i; v[1] = v[0] + 1; v[2] = v[0] + n + 1;
						wt[0] = 1.0f - cu; wt[1] = cu - cv; wt[2] = cv;
					} else {
						v[0] = (size_t)j * n + i; v[1] = v[0] + n; v[2] = v[0] + n + 1;
						wt[0] = 1.0f - cv; wt[1] = cv - cu; wt[2] = cu;
					}
					const float want = lerpf(a->y, b->y, u) - (pass < 7 ? 0.24f : 0.20f);
					const float have = g->h[v[0]] * wt[0] + g->h[v[1]] * wt[1] + g->h[v[2]] * wt[2];
					const float norm = wt[0] * wt[0] + wt[1] * wt[1] + wt[2] * wt[2];
					const float err = want - have;
					/* The last passes only push ground down that still shows through the road. */
					if (fabsf(err) < 0.04f || norm < 0.05f || (pass >= 7 && err > -0.06f))
						continue;
					for (int m = 0; m < 3; ++m) {
						if (wt[m] < 0.02f)
							continue;
						/* Rivers and lakes keep their beds. */
						const int vi = (int)(v[m] % n), vj = (int)(v[m] / n);
						const float water = g->wlevel[gen_bindex(g, gen_x(g, vi), gen_x(g, vj))];
						if (water != WORLD_DRY && g->h[v[m]] < water)
							continue;
						float moved = g->h[v[m]] + 0.6f * err * wt[m] / norm;
						/* Conflicting roads must not drag the ground far from where it was. */
						moved = clampf(moved, start[v[m]] - 1.4f, start[v[m]] + 1.4f);
						g->h[v[m]] = moved;
					}
				}
			}
		}
	free(start);
}

bool gen_carve_roads(F3DSGen *g)
{
	F3DSWorld *w = g->w;
	const size_t n = (size_t)w->n * BAND;
	/* Under and beside a road, the ground follows the closest point of it:
	 * "core" is that distance in eighths of a metre. */
	uint8_t *core = malloc(n);
	int16_t *level = malloc(sizeof(int16_t) * n);
	uint8_t *weight = malloc(n);
	int16_t *blend = malloc(sizeof(int16_t) * n);
	if (!core || !level || !weight || !blend) {
		free(level);
		free(core);
		free(weight);
		free(blend);
		return false;
	}
	for (int top = 0; top < w->n; top += BAND) {
		const int bottom = top + BAND < w->n ? top + BAND - 1 : w->n - 1;
		memset(core, NO_CORE, n);
		memset(weight, 0, n);
		for (int s = 0; s + 1 < w->sampleCount; ++s) {
			const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
			if ((a->flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_TUNNEL)) ||
			    ((a->flags & b->flags) & F3DS_SAMPLE_BRIDGE))
				continue;
			const float half = road_half_width(a->type);
			const float inner = half + 11.4f, outer = half + 30.0f;
			int i0, i1, j0 = top, j1 = bottom;
			if (!segment_box(w, a, b, outer, &i0, &i1, &j0, &j1))
				continue;
			const float dx = b->x - a->x, dz = b->z - a->z;
			const float len2 = dx * dx + dz * dz;
			for (int j = j0; j <= j1; ++j)
				for (int i = i0; i <= i1; ++i) {
					const float x = gen_x(g, i), z = gen_x(g, j);
					const float u = len2 > 0.0f ?
						clampf(((x - a->x) * dx + (z - a->z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
					const float d = hypotf(x - a->x - dx * u, z - a->z - dz * u);
					if (d >= outer)
						continue;
					const int16_t y = (int16_t)floorf((lerpf(a->y, b->y, u) - 0.20f) / WORLD_HEIGHT_UNIT);
					const size_t k = (size_t)(j - top) * w->n + i;
					if (d <= inner) {
						const uint8_t q = (uint8_t)(d * 8.0f);
						if (q < core[k] || (q == core[k] && y < level[k])) {
							core[k] = q;
							level[k] = y;
						}
					} else {
						const int t = (int)(255.0f * (1.0f - smoothstepf((d - inner) / (outer - inner))));
						if (t > weight[k]) {
							weight[k] = (uint8_t)t;
							blend[k] = y;
						}
					}
				}
		}
		for (int j = top; j <= bottom; ++j)
			for (int i = 0; i < w->n; ++i) {
				const size_t k = (size_t)(j - top) * w->n + i;
				float *h = &g->h[(size_t)j * w->n + i];
				float target;
				if (core[k] != NO_CORE)
					target = level[k] * WORLD_HEIGHT_UNIT;
				else if (weight[k] > 0 && *h > 0.0f)
					target = lerpf(*h, blend[k] * WORLD_HEIGHT_UNIT, weight[k] / 255.0f);
				else
					continue;
				if (over_tunnel(w, gen_x(g, i), gen_x(g, j)))
					continue;
				/* Never fill in a river or lake bed. */
				const float water = g->wlevel[gen_bindex(g, gen_x(g, i), gen_x(g, j))];
				if (water != WORLD_DRY && *h < water)
					target = fminf(target, *h);
				*h = target;
			}
	}
	free(core);
	free(level);
	free(weight);
	free(blend);
	/* Where two roads run side by side at different heights, the ground
	 * must not poke through the lower one. */
	for (int s = 0; s + 1 < w->sampleCount; ++s) {
		const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
		if ((a->flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_TUNNEL)) ||
		    ((a->flags & b->flags) & F3DS_SAMPLE_BRIDGE))
			continue;
		const float half = road_half_width(a->type);
		const float reach = half + 4.5f;
		int i0, i1, j0 = 0, j1 = w->n - 1;
		segment_box(w, a, b, reach, &i0, &i1, &j0, &j1);
		const float dx = b->x - a->x, dz = b->z - a->z;
		const float len2 = dx * dx + dz * dz;
		for (int j = j0; j <= j1; ++j)
			for (int i = i0; i <= i1; ++i) {
				const float x = gen_x(g, i), z = gen_x(g, j);
				const float u = len2 > 0.0f ?
					clampf(((x - a->x) * dx + (z - a->z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
				const float d = hypotf(x - a->x - dx * u, z - a->z - dz * u);
				if (d >= reach || over_tunnel(w, x, z))
					continue;
				const float top = lerpf(a->y, b->y, u) - 0.12f + 0.25f * fmaxf(d - half, 0.0f);
				float *h = &g->h[(size_t)j * w->n + i];
				*h = fminf(*h, top);
			}
	}
	fit_ground_to_roads(g);
	return true;
}

void gen_portals(F3DSWorld *w)
{
	for (int i = 0; i < w->tunnelCount; ++i) {
		F3DSTunnel *t = &w->tunnels[i];
		const F3DSRoadSample *a = &w->samples[t->first], *b = &w->samples[t->last];
		const float length = hypotf(b->x - a->x, b->z - a->z);
		t->length = length;
		for (int e = 0; e < 2; ++e) {
			F3DSPortal *p = &t->portal[e];
			const F3DSRoadSample *m = e ? b : a;
			const float sign = e ? -1.0f : 1.0f;
			p->x = m->x;
			p->z = m->z;
			p->y = m->y;
			p->fx = sign * (b->x - a->x) / length;
			p->fz = sign * (b->z - a->z) / length;
			p->half = road_half_width(m->type) + TUNNEL_SIDE;
			/* High enough to hold the vault and the ground just behind. */
			float top = p->y + TUNNEL_CEILING + 0.7f;
			for (float s = 0.0f; s <= 4.0f; s += 4.0f)
				for (float l = -p->half; l <= p->half; l += p->half * 0.5f)
					top = fmaxf(top, world_terrain_height(w, p->x + p->fx * s - p->fz * l,
						p->z + p->fz * s + p->fx * l) + 0.3f);
			p->top = fminf(top, p->y + TUNNEL_CEILING + 3.5f);
		}
	}
}
