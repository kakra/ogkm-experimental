// SPDX-License-Identifier: MIT
#pragma once

// When a page that follows the chosen frame client draws: every sample
// while the client presents, and without a client its empty picture.
// Without frames (paused, ended) the page keeps its last picture, except
// once after the choice changed, also to a client that has ended: else the
// page would go on showing the previous client's figures under the new
// client's name.
class PageRefresh
{
public:
    // The choice changed; the page draws at its next sample in sight.
    void invalidate() { m_pending = true; }
    // Whether a draw for a changed choice is still owed.
    bool pending() const { return m_pending; }
    // A sample: whether the page draws now. shown: the page is in sight;
    // presenting: the chosen client presents frames; client: one is chosen.
    bool due(bool shown, bool presenting, bool client);

private:
    bool m_pending = false;
};
