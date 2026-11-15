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
