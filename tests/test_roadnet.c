/* Road graph and routes between places of the island. */
#include "test.h"
#include <math.h>
#include <string.h>
#include "roadnet.h"

static void check_world(uint32_t seed, int km)
{
	F3DSWorld w;
	memset(&w, 0, sizeof(w));
	CHECK(world_generate(&w, seed, seed, km, NULL, NULL));
	F3DSRoadNet net;
	CHECK(roadnet_build(&net, &w));
	CHECK(net.nodeCount > 0 && net.nodeCount <= NET_NODE_MAX);

	/* Every junction is a node, and every road leaves two nodes. */
	for (int j = 0; j < w.junctionCount; ++j) {
		bool found = false;
		for (int n = 0; n < net.nodeCount && !found; ++n)
			found = hypotf(net.node[n].x - w.junctions[j].x, net.node[n].z - w.junctions[j].z) < 3.0f;
		CHECKF(found, "seed %u: junction %d has no node", seed, j);
	}
	for (int k = 0; k < w.roadCount; ++k) {
		if (w.roads[k].count < 2)
			continue;
		const F3DSRoadSample *a = &w.samples[w.roads[k].first];
		CHECK(hypotf(net.node[net.roadNode[k][0]].x - a->x, net.node[net.roadNode[k][0]].z - a->z) < 2.1f);
		CHECK(net.roadLength[k] > 0.0f);
	}

	F3DSRoadSearch search;
	CHECK(roadsearch_init(&search, &net));
	int routes = 0, bad = 0;
	for (int a = 0; a < w.siteCount && a < 6; ++a) {
		F3DSRoadHit from;
		CHECK(world_road_search(&w, w.sites[a].roadX, w.sites[a].roadZ, &from));
		if (!roadsearch_run(&search, &net, from.sample, from.t, NET_RACING))
			continue;
		for (int b = 0; b < w.siteCount; ++b) {
			if (a == b)
				continue;
			F3DSRoadHit to;
			if (!world_road_search(&w, w.sites[b].roadX, w.sites[b].roadZ, &to))
				continue;
			if (!isfinite(roadsearch_cost_to(&search, &net, to.sample, to.t)))
				continue;
			F3DSRoute route;
			route_init(&route);
			const bool built = roadsearch_route(&search, &net, to.sample, to.t, &route);
			CHECK(built);
			if (!built)
				continue;
			++routes;
			bad += route_check(&route, 10.0f);
			const float straight = hypotf(w.sites[a].roadX - w.sites[b].roadX, w.sites[a].roadZ - w.sites[b].roadZ);
			CHECKF(route.length + 20.0f >= straight, "seed %u: route %f shorter than %f", seed, route.length, straight);
			CHECK(hypotf(route.point[0].x - from.x, route.point[0].z - from.z) < 1.0f);
			CHECK(hypotf(route.point[route.count - 1].x - to.x, route.point[route.count - 1].z - to.z) < 1.0f);
			/* Distances grow and match the samples. */
			for (int i = 1; i < route.count; ++i)
				CHECK(route.point[i].dist > route.point[i - 1].dist);
			/* Only allowed roads. */
			for (int i = 0; i < route.count; ++i)
				CHECK(route.point[i].type != F3DS_ROAD_HIDDEN);
			route_free(&route);
		}
	}
	CHECKF(routes > 0, "seed %u km %d: no route between sites", seed, km);
	CHECKF(bad == 0, "seed %u km %d: %d route problems", seed, km, bad);
	roadsearch_free(&search);
	roadnet_free(&net);
	world_free(&w);
}

void test_roadnet(void)
{
	check_world(1u, 4);
	check_world(7u, 8);
	check_world(12345u, 3);
}
