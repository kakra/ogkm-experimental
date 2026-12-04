// SPDX-License-Identifier: MIT
#include "videoranking.h"

#include <algorithm>
#include <cmath>

void VideoRanking::update(int64_t now_ns, const std::vector<NvmlProcess> &processes)
{
    for (const NvmlProcess &p : processes) {
        const bool video = p.decoder || p.encoder || p.jpeg || p.ofa;
        auto it = std::find_if(m_rows.begin(), m_rows.end(), [&](const Row &r) { return r.pid == p.pid; });
        if (it == m_rows.end()) {
            // A process that uses no video engine is not listed.
            if (!video)
                continue;
            // The first sample as it is.
            Row r;
            r.pid = p.pid;
            r.decoder = p.decoder;
            r.encoder = p.encoder;
            r.jpeg = p.jpeg;
            r.ofa = p.ofa;
            r.sm = p.sm;
            m_rows.push_back(r);
            it = m_rows.end() - 1;
        }
        it->name = p.name;
        it->target = p;
        if (video)
            it->active = now_ns;
    }
    m_rows.erase(std::remove_if(m_rows.begin(), m_rows.end(),
                                [&](const Row &r) { return now_ns - r.active >= kGone; }),
                 m_rows.end());
}

void VideoRanking::advance(int64_t now_ns)
{
    const double dt = m_last ? double(now_ns - m_last) / 1e9 : 0;
    m_last = now_ns;
    if (dt > 0) {
        const double alpha = 1.0 - std::exp(-dt / kTau);
        auto smooth = [alpha](double &value, unsigned x) { value += alpha * (double(x) - value); };
        for (Row &r : m_rows) {
            smooth(r.decoder, r.target.decoder);
            smooth(r.encoder, r.target.encoder);
            smooth(r.jpeg, r.target.jpeg);
            smooth(r.ofa, r.target.ofa);
            smooth(r.sm, r.target.sm);
        }
    }
    // One step up at a time for a row that stayed ahead long enough.
    for (size_t i = 1; i < m_rows.size(); ++i) {
        Row &below = m_rows[i];
        const Row &above = m_rows[i - 1];
        if (!(below.video() > above.video() + kMargin)) {
            below.aheadSince = 0;
            continue;
        }
        if (!below.aheadSince)
            below.aheadSince = now_ns;
        if (now_ns - below.aheadSince >= kHold) {
            below.aheadSince = 0;
            std::swap(m_rows[i - 1], m_rows[i]);
        }
    }
}

void VideoRanking::drop(unsigned pid)
{
    m_rows.erase(std::remove_if(m_rows.begin(), m_rows.end(), [&](const Row &r) { return r.pid == pid; }),
                 m_rows.end());
}
