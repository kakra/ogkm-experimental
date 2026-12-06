// SPDX-License-Identifier: MIT
#include "pwprofiler.h"

#include <spa/param/profiler.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>

namespace {

// The struct of a driverBlock or followerBlock.
bool parseBlock(const spa_pod *pod, audio::Block &b, bool follower)
{
    int32_t id = 0;
    const char *name = nullptr;
    spa_fraction latency{0, 0};
    int32_t xruns = -1;
    bool async = false;
    // A follower adds whether it runs async; older servers leave out the
    // xruns and that.
    int res = follower ? spa_pod_parse_struct(pod, SPA_POD_Int(&id), SPA_POD_String(&name),
                                              SPA_POD_Long(&b.prevSignal), SPA_POD_Long(&b.signal),
                                              SPA_POD_Long(&b.awake), SPA_POD_Long(&b.finish),
                                              SPA_POD_Int(&b.status), SPA_POD_Fraction(&latency),
                                              SPA_POD_OPT_Int(&xruns), SPA_POD_OPT_Bool(&async))
                       : spa_pod_parse_struct(pod, SPA_POD_Int(&id), SPA_POD_String(&name),
                                              SPA_POD_Long(&b.prevSignal), SPA_POD_Long(&b.signal),
                                              SPA_POD_Long(&b.awake), SPA_POD_Long(&b.finish),
                                              SPA_POD_Int(&b.status), SPA_POD_Fraction(&latency),
                                              SPA_POD_OPT_Int(&xruns));
    if (res < 0)
        return false;
    b.id = uint32_t(id);
    b.name = name ? name : "";
    b.latencyNum = latency.num;
    b.latencyDenom = latency.denom;
    b.hasXruns = xruns >= 0;
    b.xruns = b.hasXruns ? uint32_t(xruns) : 0;
    b.async = async;
    return true;
}

bool parseInfo(const spa_pod *pod, audio::Point &p)
{
    int64_t count = 0;
    float load[3] = {};
    int32_t xruns = 0;
    if (spa_pod_parse_struct(pod, SPA_POD_Long(&count), SPA_POD_Float(&load[0]), SPA_POD_Float(&load[1]),
                             SPA_POD_Float(&load[2]), SPA_POD_Int(&xruns)) < 0)
        return false;
    p.cycles = count;
    p.xruns = uint32_t(xruns);
    return true;
}

bool parseClock(const spa_pod *pod, audio::Point &p)
{
    int32_t flags = 0, id = 0;
    const char *name = nullptr;
    int64_t nsec = 0, position = 0, next = 0;
    spa_fraction rate{0, 0};
    double rateDiff = 0;
    // The rest (transport state, cycle, xrun time) came with later
    // servers; not needed here.
    if (spa_pod_parse_struct(pod, SPA_POD_Int(&flags), SPA_POD_Int(&id), SPA_POD_String(&name),
                             SPA_POD_Long(&nsec), SPA_POD_Fraction(&rate), SPA_POD_Long(&position),
                             SPA_POD_Long(&p.duration), SPA_POD_Long(&p.delay), SPA_POD_Double(&rateDiff),
                             SPA_POD_Long(&next)) < 0)
        return false;
    p.rateNum = rate.num;
    p.rateDenom = rate.denom;
    return true;
}

} // namespace

std::vector<audio::Point> parseProfile(const spa_pod *pod)
{
    std::vector<audio::Point> points;
    if (!pod || !spa_pod_is_struct(pod))
        return points;
    spa_pod *o;
    SPA_POD_STRUCT_FOREACH(const_cast<spa_pod *>(pod), o) {
        if (!spa_pod_is_object_type(o, SPA_TYPE_OBJECT_Profiler))
            continue;
        audio::Point p;
        bool ok = true;
        spa_pod_prop *prop;
        SPA_POD_OBJECT_FOREACH(reinterpret_cast<spa_pod_object *>(o), prop) {
            switch (prop->key) {
            case SPA_PROFILER_info:
                ok = parseInfo(&prop->value, p);
                break;
            case SPA_PROFILER_clock:
                ok = parseClock(&prop->value, p);
                break;
            case SPA_PROFILER_driverBlock:
                ok = p.hasDriver = parseBlock(&prop->value, p.driver, false);
                break;
            case SPA_PROFILER_followerBlock: {
                // A follower that does not parse is left out, as in pw-top.
                audio::Block b;
                if (parseBlock(&prop->value, b, true))
                    p.followers.push_back(std::move(b));
                break;
            }
            default:
                break;
            }
            if (!ok)
                break;
        }
        if (ok && p.hasDriver)
            points.push_back(std::move(p));
    }
    return points;
}
