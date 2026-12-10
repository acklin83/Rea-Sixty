//
// Parameter Groups: who mirrors a write, and which instance speaks for a track
// (Frank 2026-12-10). Pins the two pure rules in ParameterGroups.h:
//   - isGroupTarget: a member mirrors the leader only when both share an ACTIVE
//     group. Before, any track wrote into every active group: a 4K E on an
//     ungrouped track 3 dragged grouped tracks 1 and 2 along.
//   - instanceBroadcasts: only the instance under the leader's cursor
//     broadcasts ("es sollen die instanzen unter dem cursor zusammen laufen,
//     wie bei temporary groups"). A 4K B moved with the mouse while the cursor
//     sat on the 4K E above it broadcast as that 4K E.
//   - EchoLedger: REAPER reports a group write back after the broadcast has
//     returned; the report must be recognised once and dropped, or A and B
//     broadcast to each other without end (1.16 million log lines, Windows).
//
// Build: part of the reaper_uf8 CMake project (test_param_groups target).
//

#include "ParameterGroups.h"

#include <cstdio>
#include <cstdlib>

#define EXPECT(cond) do {                                              \
    if (!(cond)) {                                                     \
        std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__,   \
                     #cond);                                           \
        std::exit(1);                                                  \
    }                                                                  \
} while(0)

using uf8::param_groups::isGroupTarget;
using uf8::param_groups::instanceBroadcasts;
using uf8::param_groups::EchoLedger;

int main()
{
    constexpr uint8_t G1 = 1u << 0, G2 = 1u << 1, G3 = 1u << 2;

    // --- Frank's case: tracks 1 + 2 in group 1 (on), track 3 in none ---------
    EXPECT( isGroupTarget(G1, G1, G1));   // 1 -> 2
    EXPECT(!isGroupTarget(0,  G1, G1));   // 3 -> 1 / 2: not a member, reaches nobody
    EXPECT(!isGroupTarget(G1, 0,  G1));   // 1 -> 3: not a member, untouched

    // --- group off: nobody mirrors --------------------------------------------
    EXPECT(!isGroupTarget(G1, G1, 0));
    EXPECT(!isGroupTarget(G1, G1, G2));   // only group 2 is on

    // --- two active groups do not leak into each other -------------------------
    EXPECT(!isGroupTarget(G1, G2, G1 | G2));
    EXPECT( isGroupTarget(G2, G2, G1 | G2));

    // --- a track in two groups reaches both, but only through ACTIVE ones -------
    EXPECT( isGroupTarget(G1 | G2, G2, G1 | G2));
    EXPECT( isGroupTarget(G1 | G2, G1, G1 | G2));
    EXPECT(!isGroupTarget(G1 | G2, G2, G1));      // group 2 off
    EXPECT( isGroupTarget(G1 | G3, G3 | G2, G3)); // shared group 3 is on

    // --- the instance under the cursor speaks for the track --------------------
    // Track 1: 4K E at fx 0 (cursor), 4K B at fx 1.
    EXPECT( instanceBroadcasts(0, 0));    // 4K E moved: group follows
    EXPECT(!instanceBroadcasts(1, 0));    // 4K B moved, cursor on 4K E: nothing else moves
    EXPECT( instanceBroadcasts(1, 1));    // cursor moved to 4K B: now it leads
    EXPECT(!instanceBroadcasts(-1, 0));   // unknown instance never broadcasts
    EXPECT(!instanceBroadcasts(0, -1));   // no CS instance on the track

    // --- echoes of our own writes ---------------------------------------------
    {
        int a = 0, b = 0;                       // two tracks, only their address counts
        EchoLedger L;
        // Leader A moved to 0.515: the group writes B, then cements A.
        L.note(&b, 0, 31, 0.515, 1000);
        L.note(&a, 0, 31, 0.515, 1000);
        // REAPER reports both later: both are ours, nothing goes back out.
        EXPECT( L.consume(&b, 0, 31, 0.515, 1030));
        EXPECT( L.consume(&a, 0, 31, 0.515, 1030));
        // Each is consumed once: a second report is a real edit again.
        EXPECT(!L.consume(&b, 0, 31, 0.515, 1040));
        EXPECT(L.size() == 0);

        // A controller move to another value is never mistaken for an echo.
        L.note(&b, 0, 31, 0.515, 2000);
        EXPECT(!L.consume(&b, 0, 31, 0.600, 2010));
        // Other track / plug-in / parameter: not an echo either.
        EXPECT(!L.consume(&a, 0, 31, 0.515, 2010));
        EXPECT(!L.consume(&b, 1, 31, 0.515, 2010));
        EXPECT(!L.consume(&b, 0, 30, 0.515, 2010));
        EXPECT( L.consume(&b, 0, 31, 0.515, 2010));

        // A note nobody reports back expires, so it cannot swallow a later edit.
        L.note(&b, 0, 31, 0.25, 3000);
        EXPECT(!L.consume(&b, 0, 31, 0.25, 3000 + EchoLedger::kTtlMs + 1));
        EXPECT(L.size() == 0);

        // Two writes of one parameter before REAPER reports: two echoes.
        L.note(&b, 0, 5, 0.1, 4000);
        L.note(&b, 0, 5, 0.2, 4010);
        EXPECT( L.consume(&b, 0, 5, 0.2, 4020));
        EXPECT( L.consume(&b, 0, 5, 0.1, 4020));

        // A runaway never grows without bound.
        for (int i = 0; i < 5000; ++i) L.note(&a, 0, i, 0.5, 5000);
        EXPECT(L.size() <= EchoLedger::kMaxLen);
    }

    std::printf("test_param_groups: OK\n");
    return 0;
}
