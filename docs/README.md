# Documentation

Start with [`CONTEXT.md`](CONTEXT.md) if you are picking up the work.

| File | What |
|---|---|
| [`findings.md`](findings.md) | Root cause and call chain, the historical nine-drop dataset, the separate 12-31 stock incident and stock RM classification measurement. |
| [`review-summary.md`](review-summary.md) | Initial upstream design reviews; B's 19 rounds and Fable fixes; A's 12 rounds and narrowing to reporting only. |
| [`design.md`](design.md) | Final B loss handling, native-export policy, wait bounds and accepted risks; A's reporting-only contract. |
| [`test-plan.md`](test-plan.md) | Bounded hardware test ladder, stop criteria, rollback. |
| [`CONTEXT.md`](CONTEXT.md) | Handover: repository layout, how patches are produced and ported, gates, packaging plan, open items. |
| [`evidence/`](evidence/) | Sanitized log excerpts and source excerpts, with the scripts that made them. |
| [`../tests/README.md`](../tests/README.md) | Apply both patches, copy tests into a driver checkout and run the ten userspace suites. |
| [`../scripts/egpu-query/README.md`](../scripts/egpu-query/README.md) | Build/run the read-only stock RM query; negative replies and the missing positive control. |
