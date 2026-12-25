/* Road graph and routes. */
#include <stdlib.h>
#include <string.h>
#include "roadnet.h"

#define NODE_MERGE 2.0f      /* ends of roads closer than this are one node */
#define GAP_LIMIT 16.0f      /* a route may not jump further between samples */
#define TURN_LIMIT 2.35f     /* rad, sharpest turn within two samples */

float roadnet_cost(int type)
{
	switch (type) {
	case F3DS_ROAD_HIGHWAY: return 0.8f;
	case F3DS_ROAD_MAIN: return 1.0f;
	case F3DS_ROAD_SECONDARY: return 1.15f;
	case F3DS_ROAD_STREET: return 1.5f;
	default: return 2.0f;
	}
}

static float seg_length(const F3DSWorld *w, int s)
{
	return hypotf(w->samples[s + 1].x - w->samples[s].x, w->samples[s + 1].z - w->samples[s].z);
}

static int find_node(const F3DSRoadNet *net, float x, float z)
{
	for (int n = 0; n < net->nodeCount; ++n) {
		const float dx = net->node[n].x - x, dz = net->node[n].z - z;
		if (dx * dx + dz * dz < NODE_MERGE * NODE_MERGE)
			return n;
	}
	return -1;
}

static int add_node(F3DSRoadNet *net, float x, float z)
{
	int n = find_node(net, x, z);
	if (n < 0 && net->nodeCount < NET_NODE_MAX) {
		n = net->nodeCount++;
		net->node[n].x = x;
		net->node[n].z = z;
		net->node[n].arms = 0;
	}
	return n;
}

bool roadnet_build(F3DSRoadNet *net, const F3DSWorld *w)
{
	memset(net, 0, sizeof(*net));
	net->world = w;
	net->roadCount = w->roadCount;
	net->node = calloc(NET_NODE_MAX, sizeof(F3DSNetNode));
	net->roadNode = calloc(WORLD_ROAD_MAX, sizeof(*net->roadNode));
	net->roadLength = calloc(WORLD_ROAD_MAX, sizeof(float));
	if (!net->node || !net->roadNode || !net->roadLength) {
		roadnet_free(net);
		return false;
	}
	for (int k = 0; k < w->roadCount; ++k) {
		const F3DSRoad *road = &w->roads[k];
		net->roadNode[k][0] = net->roadNode[k][1] = 0;
		if (road->count < 2)
			continue;
		float len = 0.0f;
		for (int i = 0; i + 1 < road->count; ++i)
			len += seg_length(w, road->first + i);
		net->roadLength[k] = len;
		const F3DSRoadSample *a = &w->samples[road->first], *b = &w->samples[road->first + road->count - 1];
		const int na = add_node(net, a->x, a->z), nb = add_node(net, b->x, b->z);
		if (na < 0 || nb < 0) {
			roadnet_free(net);
			return false;
		}
		net->roadNode[k][0] = (uint16_t)na;
		net->roadNode[k][1] = (uint16_t)nb;
		const int ends[2] = { na, nb };
		for (int e = 0; e < 2; ++e) {
			F3DSNetNode *n = &net->node[ends[e]];
			if (n->arms < NET_ARM_MAX) {
				n->arm[n->arms].road = (uint16_t)k;
				n->arm[n->arms].end = (uint8_t)e;
				++n->arms;
			}
		}
	}
	return true;
}

void roadnet_free(F3DSRoadNet *net)
{
	free(net->node);
	free(net->roadNode);
	free(net->roadLength);
	memset(net, 0, sizeof(*net));
}

int roadnet_road_of_sample(const F3DSRoadNet *net, int sample)
{
	const F3DSWorld *w = net->world;
	for (int k = 0; k < w->roadCount; ++k)
		if (sample >= w->roads[k].first && sample + 1 < w->roads[k].first + w->roads[k].count)
			return k;
	return -1;
}

/* ------------------------------------------------------------ the search -- */

/* Position along a road, in samples from its first one. */
static float road_u(const F3DSWorld *w, int road, int sample, float t)
{
	return (float)(sample - w->roads[road].first) + t;
}

/* Distance from the first sample of a road to position u. */
static float along(const F3DSWorld *w, int road, float u)
{
	const F3DSRoad *r = &w->roads[road];
	int whole = (int)u;
	if (whole > r->count - 2)
		whole = r->count - 2;
	if (whole < 0)
		whole = 0;
	float d = 0.0f;
	for (int i = 0; i < whole; ++i)
		d += seg_length(w, r->first + i);
	return d + seg_length(w, r->first + whole) * (u - (float)whole);
}

bool roadsearch_init(F3DSRoadSearch *s, const F3DSRoadNet *net)
{
	memset(s, 0, sizeof(*s));
	s->cost = malloc(sizeof(float) * (size_t)(net->nodeCount ? net->nodeCount : 1));
	s->arrive = malloc(sizeof(int32_t) * (size_t)(net->nodeCount ? net->nodeCount : 1));
	s->parent = malloc(sizeof(int32_t) * (size_t)(net->nodeCount ? net->nodeCount : 1));
	if (!s->cost || !s->arrive || !s->parent) {
		roadsearch_free(s);
		return false;
	}
	s->startRoad = -1;
	return true;
}

void roadsearch_free(F3DSRoadSearch *s)
{
	free(s->cost);
	free(s->arrive);
	free(s->parent);
	memset(s, 0, sizeof(*s));
}

typedef struct { float cost; int node; } HeapItem;

static void heap_push(HeapItem *h, int *n, float cost, int node)
{
	int i = (*n)++;
	while (i > 0 && h[(i - 1) / 2].cost > cost) {
		h[i] = h[(i - 1) / 2];
		i = (i - 1) / 2;
	}
	h[i].cost = cost;
	h[i].node = node;
}

static HeapItem heap_pop(HeapItem *h, int *n)
{
	const HeapItem top = h[0];
	const HeapItem last = h[--(*n)];
	int i = 0;
	for (;;) {
		int c = 2 * i + 1;
		if (c >= *n)
			break;
		if (c + 1 < *n && h[c + 1].cost < h[c].cost)
			++c;
		if (h[c].cost >= last.cost)
			break;
		h[i] = h[c];
		i = c;
	}
	if (*n > 0)
		h[i] = last;
	return top;
}

static bool allowed(uint32_t types, int type)
{
	return type >= 0 && type < 32 && (types & (1u << type)) != 0;
}

bool roadsearch_run(F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t, uint32_t types)
{
	const F3DSWorld *w = net->world;
	const int road = roadnet_road_of_sample(net, sample);
	s->startRoad = -1;
	for (int n = 0; n < net->nodeCount; ++n) {
		s->cost[n] = INFINITY;
		s->arrive[n] = -1;
		s->parent[n] = -1;
	}
	if (road < 0 || !allowed(types, w->roads[road].type))
		return false;
	s->startRoad = road;
	s->startSample = sample;
	s->startT = t;
	s->types = types;
	const float k = roadnet_cost(w->roads[road].type);
	const float d = along(w, road, road_u(w, road, sample, t));
	HeapItem *heap = malloc(sizeof(HeapItem) * (size_t)(net->nodeCount * NET_ARM_MAX + 8));
	if (!heap)
		return false;
	int heapSize = 0;
	const int ends[2] = { net->roadNode[road][0], net->roadNode[road][1] };
	const float cost[2] = { d * k, (net->roadLength[road] - d) * k };
	for (int e = 0; e < 2; ++e)
		if (cost[e] < s->cost[ends[e]]) {
			s->cost[ends[e]] = cost[e];
			s->arrive[ends[e]] = -1 - e;
			heap_push(heap, &heapSize, cost[e], ends[e]);
		}
	while (heapSize > 0) {
		const HeapItem top = heap_pop(heap, &heapSize);
		if (top.cost > s->cost[top.node])
			continue;
		const F3DSNetNode *n = &net->node[top.node];
		for (int a = 0; a < n->arms; ++a) {
			const int r = n->arm[a].road;
			if (!allowed(types, w->roads[r].type))
				continue;
			const int to = net->roadNode[r][1 - n->arm[a].end];
			const float c = top.cost + net->roadLength[r] * roadnet_cost(w->roads[r].type);
			if (c < s->cost[to]) {
				s->cost[to] = c;
				s->arrive[to] = r * 2 + n->arm[a].end;
				s->parent[to] = top.node;
				heap_push(heap, &heapSize, c, to);
			}
		}
	}
	free(heap);
	return true;
}

/* The quickest way into a road: through one of its ends, or along the start
 * road. "via" receives the end used (0, 1) or 2 for the direct way. */
static float cost_into(const F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t, int *via)
{
	const F3DSWorld *w = net->world;
	const int road = roadnet_road_of_sample(net, sample);
	*via = -1;
	if (road < 0 || s->startRoad < 0 || !allowed(s->types, w->roads[road].type))
		return INFINITY;
	const float k = roadnet_cost(w->roads[road].type);
	const float d = along(w, road, road_u(w, road, sample, t));
	float best = INFINITY;
	const float c0 = s->cost[net->roadNode[road][0]] + d * k;
	const float c1 = s->cost[net->roadNode[road][1]] + (net->roadLength[road] - d) * k;
	if (c0 < best) { best = c0; *via = 0; }
	if (c1 < best) { best = c1; *via = 1; }
	if (road == s->startRoad) {
		const float ds = along(w, road, road_u(w, road, s->startSample, s->startT));
		const float c = fabsf(d - ds) * k;
		if (c <= best) { best = c; *via = 2; }
	}
	return best;
}

float roadsearch_cost_to(const F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t)
{
	int via;
	return cost_into(s, net, sample, t, &via);
}

/* ---------------------------------------------------------------- routes -- */

void route_init(F3DSRoute *r)
{
	memset(r, 0, sizeof(*r));
}

void route_free(F3DSRoute *r)
{
	free(r->point);
	memset(r, 0, sizeof(*r));
}

static bool push_point(F3DSRoute *r, const F3DSRoutePoint *p)
{
	if (r->count > 0) {
		const F3DSRoutePoint *last = &r->point[r->count - 1];
		const float d = hypotf(p->x - last->x, p->z - last->z);
		if (d < 0.5f)
			return true;
	}
	if (r->count >= ROUTE_POINT_MAX)
		return false;
	if (r->count >= r->capacity) {
		const int cap = r->capacity ? r->capacity * 2 : 512;
		F3DSRoutePoint *grown = realloc(r->point, sizeof(F3DSRoutePoint) * (size_t)cap);
		if (!grown)
			return false;
		r->point = grown;
		r->capacity = cap;
	}
	F3DSRoutePoint q = *p;
	q.dist = r->count > 0 ? r->point[r->count - 1].dist + hypotf(p->x - r->point[r->count - 1].x,
		p->z - r->point[r->count - 1].z) : 0.0f;
	r->point[r->count++] = q;
	r->length = q.dist;
	return true;
}

static F3DSRoutePoint sample_point(const F3DSWorld *w, int road, float u)
{
	const F3DSRoad *rd = &w->roads[road];
	int i = (int)floorf(u);
	if (i > rd->count - 2)
		i = rd->count - 2;
	if (i < 0)
		i = 0;
	const float t = clampf(u - (float)i, 0.0f, 1.0f);
	const F3DSRoadSample *a = &w->samples[rd->first + i], *b = a + 1;
	F3DSRoutePoint p;
	p.x = lerpf(a->x, b->x, t);
	p.z = lerpf(a->z, b->z, t);
	p.y = lerpf(a->y, b->y, t);
	p.dist = 0.0f;
	p.type = a->type;
	p.use = a->use;
	p.flags = (uint8_t)(a->flags | (t > 0.5f ? b->flags : 0u));
	p.reserved = 0;
	return p;
}

/* Samples of a road between two positions, in the order driven. */
static bool road_part(F3DSRoute *r, const F3DSWorld *w, int road, float u0, float u1)
{
	F3DSRoutePoint p = sample_point(w, road, u0);
	if (!push_point(r, &p))
		return false;
	if (u1 > u0) {
		for (int k = (int)floorf(u0) + 1; (float)k < u1; ++k) {
			p = sample_point(w, road, (float)k);
			if (!push_point(r, &p))
				return false;
		}
	} else {
		for (int k = (int)ceilf(u0) - 1; (float)k > u1; --k) {
			p = sample_point(w, road, (float)k);
			if (!push_point(r, &p))
				return false;
		}
	}
	p = sample_point(w, road, u1);
	return push_point(r, &p);
}

bool roadsearch_route(const F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t,
	F3DSRoute *out)
{
	const F3DSWorld *w = net->world;
	int via;
	const float cost = cost_into(s, net, sample, t, &via);
	route_free(out);
	if (!isfinite(cost))
		return false;
	const int target = roadnet_road_of_sample(net, sample);
	const float uT = road_u(w, target, sample, t);
	if (via == 2)
		return road_part(out, w, target, road_u(w, s->startRoad, s->startSample, s->startT), uT);

	/* Nodes from the target back to the start road. */
	int arms[NET_NODE_MAX], n = 0;
	int node = net->roadNode[target][via];
	while (node >= 0 && n < NET_NODE_MAX) {
		arms[n] = s->arrive[node];
		++n;
		if (s->parent[node] < 0)
			break;
		node = s->parent[node];
	}
	if (n == 0 || arms[n - 1] >= 0)
		return false;

	/* Along the start road to the first node. */
	const int startEnd = -1 - arms[n - 1];
	const int sr = s->startRoad;
	const float uS = road_u(w, sr, s->startSample, s->startT);
	const float uEnd = startEnd ? (float)(w->roads[sr].count - 1) : 0.0f;
	if (!road_part(out, w, sr, uS, uEnd))
		return false;
	/* Then every stretch from node to node. */
	for (int i = n - 2; i >= 0; --i) {
		const int road = arms[i] / 2, end = arms[i] % 2;
		const float last = (float)(w->roads[road].count - 1);
		if (!road_part(out, w, road, end ? last : 0.0f, end ? 0.0f : last))
			return false;
	}
	/* And into the target road. */
	const float uIn = via ? (float)(w->roads[target].count - 1) : 0.0f;
	return road_part(out, w, target, uIn, uT);
}

int route_index_at(const F3DSRoute *r, float dist)
{
	if (r->count < 2 || dist <= 0.0f)
		return 0;
	int lo = 0, hi = r->count - 1;
	while (lo < hi) {
		const int mid = (lo + hi + 1) / 2;
		if (r->point[mid].dist <= dist)
			lo = mid;
		else
			hi = mid - 1;
	}
	return lo;
}

void route_at(const F3DSRoute *r, float dist, float *x, float *z, float *yaw)
{
	if (r->count < 2) {
		*x = *z = *yaw = 0.0f;
		return;
	}
	const int i = route_index_at(r, dist) < r->count - 1 ? route_index_at(r, dist) : r->count - 2;
	const F3DSRoutePoint *a = &r->point[i], *b = &r->point[i + 1];
	const float span = b->dist - a->dist;
	const float u = span > 0.0f ? clampf((dist - a->dist) / span, 0.0f, 1.0f) : 0.0f;
	*x = lerpf(a->x, b->x, u);
	*z = lerpf(a->z, b->z, u);
	*yaw = atan2f(b->x - a->x, b->z - a->z);
}

int route_check(const F3DSRoute *r, float minLength)
{
	int problems = 0;
	if (r->count < 2 || r->length < minLength)
		++problems;
	for (int i = 1; i < r->count; ++i)
		if (hypotf(r->point[i].x - r->point[i - 1].x, r->point[i].z - r->point[i - 1].z) > GAP_LIMIT)
			++problems;
	for (int i = 2; i + 2 < r->count; ++i) {
		const float ax = r->point[i].x - r->point[i - 2].x, az = r->point[i].z - r->point[i - 2].z;
		const float bx = r->point[i + 2].x - r->point[i].x, bz = r->point[i + 2].z - r->point[i].z;
		const float la = hypotf(ax, az), lb = hypotf(bx, bz);
		if (la < 1.0f || lb < 1.0f)
			continue;
		const float c = (ax * bx + az * bz) / (la * lb);
		if (acosf(clampf(c, -1.0f, 1.0f)) > TURN_LIMIT)
			++problems;
	}
	return problems;
}
