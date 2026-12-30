# Documentation

Start with [`CONTEXT.md`](CONTEXT.md) if you are picking up the work.

| File | What |
|---|---|
| [`findings.md`](findings.md) | The incident, the root cause (an endless loop in nvidia-modeset under a global lock), the call chain with file:line, and proof from 9 GPU drops. |
| [`review-summary.md`](review-summary.md) | Committee verdicts on PR #985 and PR #981, confirmed blockers with code locations, split opinions, and why we wrote our own patch. |
| [`design.md`](design.md) | What patches 0001 (surprise removal) and 0002 (classification) are meant to do. Design intent; the code is authoritative. |
| [`test-plan.md`](test-plan.md) | Bounded hardware test ladder, stop criteria, rollback. |
| [`CONTEXT.md`](CONTEXT.md) | Handover: repository layout, how patches are produced and ported, gates, packaging plan, open items. |
| [`evidence/`](evidence/) | Sanitized log excerpts and source excerpts, with the scripts that made them. |
