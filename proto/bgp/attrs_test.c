/*
 *	BIRD -- BGP Route Merging Tests
 *
 *	Can be freely distributed and used under the terms of the GNU GPL.
 */

#include "test/birdtest.h"
#include "test/bt-utils.h"

#include "nest/protocol.h"
#include "filter/filter.h"
#include "proto/bgp/bgp.h"


static rte
make_route(struct rte_src *src, const net_addr *prefix, ip_addr gw, const struct adata *path)
{
  struct nexthop_adata nh = { .nh.gw = gw };
  rte route = { .net = prefix, .src = src };

  ea_set_attr_data(&route.attrs, &ea_gen_nexthop, 0, nh.ad.data, sizeof(nh) - sizeof(nh.ad));
  if (path)
    bgp_set_attr_ptr(&route.attrs, BA_AS_PATH, 0, path);

  return route;
}

static uint
merged_nexthops(rte best, rte candidate)
{
  struct proto exporter = {};
  struct channel channel = { .proto = &exporter, .out_filter = FILTER_ACCEPT, .merge_limit = 16 };
  rte routes[] = { best, candidate };
  struct rt_export_feed feed = { .count_routes = ARRAY_SIZE(routes), .block = routes };
  const rte *merged = rt_export_merged(&channel, &feed, tmp_linpool, 1);

  if (!merged)
    return 0;

  const struct nexthop_adata *nh = rte_get_nexthops(merged);
  uint count = 0;
  NEXTHOP_WALK(n, nh)
    count++;

  return count;
}

static int
t_bgp_multipath(void)
{
  struct config *config = bt_config_parse(BT_CONFIG_PARSE_ROUTER_ID
    "template bgp peers {\n"
    "  disabled; local as 64512;\n"
    "  ipv4 { import all; export none; };\n"
    "  deterministic med on;\n"
    "}\n"
    "template bgp relaxed from peers { as path multipath relax on; }\n"
    "protocol bgp peer_default from peers { neighbor 192.0.2.1 as 64513; }\n"
    "protocol bgp peer_on from relaxed { neighbor 192.0.2.2 as 64513; }\n"
    "protocol bgp peer_off from relaxed {\n"
    "  neighbor 192.0.2.3 as 64513; as path multipath relax off;\n"
    "}\n");
  if (!config)
    return 0;

  const struct bgp_config *default_cf = (void *) cf_find_symbol(config, "peer_default")->proto;
  const struct bgp_config *on_cf = (void *) cf_find_symbol(config, "peer_on")->proto;
  const struct bgp_config *off_cf = (void *) cf_find_symbol(config, "peer_off")->proto;

  bt_assert(!default_cf->as_path_multipath_relax);
  bt_assert(on_cf->as_path_multipath_relax);
  bt_assert(!off_cf->as_path_multipath_relax);

  struct bgp_proto a = { .cf = default_cf, .remote_id = 1, .p.sources.class = &bgp_rte_owner_class };
  struct bgp_proto b = { .cf = off_cf, .remote_id = 2, .p.sources.class = &bgp_rte_owner_class };
  struct rte_src a_src = { .owner = &a.p.sources };
  struct rte_src b_src = { .owner = &b.p.sources };
  net_addr_ip4 prefix = NET_ADDR_IP4(ip4_build(198, 51, 100, 0), 24);
  ip_addr a_gw = ipa_build4(192, 0, 2, 1);
  ip_addr b_gw = ipa_build4(192, 0, 2, 2);
  struct adata empty = {};
  const struct adata *path = as_path_prepend(tmp_linpool, as_path_prepend(tmp_linpool, &empty, 64521), 64513);
  const struct adata *other = as_path_prepend(tmp_linpool, as_path_prepend(tmp_linpool, &empty, 64522), 64513);

  rte best = make_route(&a_src, (net_addr *) &prefix, a_gw, path);
  rte equal = make_route(&b_src, best.net, b_gw, tmp_copy_adata(path));
  rte different = make_route(&b_src, best.net, b_gw, other);

  bt_assert(merged_nexthops(best, equal) == 2);
  bt_assert(merged_nexthops(best, different) == 1);

  /* Deterministic MED still considers paths of equal length within one group. */
  struct rte_storage stored_best = { .rte = best };
  struct rte_storage stored_candidate = { .rte = different };
  struct rte_storage sentinel = { .flags = REF_OBSOLETE, .next = &stored_best };
  net network = { .routes = &sentinel };
  bt_assert(bgp_rte_better(&best, &different));
  bgp_rte_recalculate(NULL, &network, &stored_candidate, NULL, &stored_best);
  bt_assert(!(stored_candidate.pflags & BGP_REF_SUPPRESSED));

  a.cf = on_cf;
  bt_assert(merged_nexthops(best, different) == 1);
  bt_assert(merged_nexthops(different, best) == 1);
  b.cf = on_cf;
  bt_assert(merged_nexthops(best, different) == 2);

  rte shorter = make_route(&b_src, best.net, b_gw, as_path_prepend(tmp_linpool, &empty, 64513));
  bt_assert(merged_nexthops(best, shorter) == 1);

  struct bgp_config without_metric = *on_cf;
  without_metric.compare_path_lengths = 0;
  a.cf = b.cf = &without_metric;
  bt_assert(merged_nexthops(best, shorter) == 2);
  without_metric.as_path_multipath_relax = 0;
  bt_assert(merged_nexthops(best, shorter) == 1);
  bt_assert(merged_nexthops(best, different) == 1);

  a.is_interior = b.is_interior = true;
  rte empty_a = make_route(&a_src, best.net, a_gw, &empty);
  rte empty_b = make_route(&b_src, best.net, b_gw, &empty);
  rte missing_a = make_route(&a_src, best.net, a_gw, NULL);
  rte missing_b = make_route(&b_src, best.net, b_gw, NULL);
  bt_assert(merged_nexthops(empty_a, empty_b) == 2);
  bt_assert(merged_nexthops(missing_a, missing_b) == 2);
  bt_assert(merged_nexthops(empty_a, missing_b) == 1);

  return 1;
}

int
main(int argc, char *argv[])
{
  bt_init(argc, argv);
  bt_bird_init();

  bt_test_suite(t_bgp_multipath, "Test AS path comparison for BGP multipath");

  return bt_exit_value();
}
