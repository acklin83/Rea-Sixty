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

    std::printf("test_param_groups: OK\n");
    return 0;
}
