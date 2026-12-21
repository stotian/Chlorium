# R79 — frame-local trace slicing

**Status: isolated prototype; not an FPS claim.** The R78 live compiler used
two full-history passes for each prepared frame, even though trace rows are
appended in nondecreasing frame order by R72. R79 uses binary bounds to pass
only the requested frame's contiguous rows to both compiler passes and to seed
the initial roster. This changes lookup work from O(all captured rows) per pass
to O(log all rows + rows in this frame).

R72 writes rows at two sites: `MoveScope::post` and `observe`. Both assign the
current trace frame and append through `History::appendChronological`, which
rejects a frame lower than the last stored frame. Equal-frame rows retain
producer order. `History` exposes only const reads plus append/close operations;
close changes `after`/`closed`, never `frame`. Frame selection accepts the
`History` type rather than an arbitrary span, so unsorted vectors cannot reach
the binary search. If a producer breaks ordering, R72 records a fault and the
live path declines. R79 remains isolated to the live-root profile.

A 50,002-row ordered-history fixture compares frame selection and compile output
against the small reference trace. It also covers empty/before/after/gap queries,
duplicates, repeated and reversed queries, and out-of-order append rejection.
The history API prevents post-append frame edits; the test confirms closing a
row leaves its frame unchanged.

**Evidence:** `frame_checks.cpp`, source-contract and dirty-state checks pass,
including a 50,002-row ordered history fixture. Both experimental Windows DLL
profiles compile and link. CI has a dedicated step that compiles and executes
`frame_checks.cpp`; a remote CI run is not available without pushing, which this
task forbids. An earlier live smoke on the preceding R79 commit (before
`History` encapsulation) reached Grief auto 88952972 at 25–26%: 32 trace rows,
two prepared frames, 12 submissions, 30 quads, 381,984 verified bytes, zero
failures/declines. The current diff has not been run in GD. The earlier short
segment does not measure the slicing benefit at scale or prove full-level safety.
No frame-time or FPS improvement is claimed.
If trace capture ever reorders or backfills rows, append rejection quarantines it.

## Follow-up on GD 2.2091, source only

The seed now builds one index for at most 128 address/UID pairs. Both compilation
and live drawing use it. A lookup can reject an unrelated address without reading
the sprite UID. A matching address still requires an exact UID and a live atlas
check before capture. The owner thread traverses the current Cocos list in order
and fills fresh rows in bounded storage. Overflow declines the entire draw.

Compilation records one slot per selected trace row and counts the rows for each
actor. A prefix sum gives each enabled actor a disjoint range in one index array.
Emission follows trace order, keeps adjacent command deduplication and drops all
rows for actors invalidated at any point in the frame. The old per-actor vectors
are gone. The earlier smoke and fixture results predate these changes. No build,
runtime comparison or new timing was performed for this revision.
