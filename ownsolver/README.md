# ownsolver

`bmown.cpp` is the project's own CDCL tile solver for Builderment belt layouts (`make` builds `bmown`). Python drivers:
`run.py` (one spec, seed portfolios), `lns.py` (band LNS), `allsol.py` (every necessity-only layout in a box),
`necform.py` (the piece rules N1-N4), `tidy.py`; tests and the race harness are in `tests/`.

## Measured, not adopted

- reach() skip-cache: the same search (identical conflicts with `--reprobe-det` on 7 specs), but no speed gain,
  since only about 8% of calls can be skipped (RESEARCH 19).
- Constant-factor work in general: each change considered (reach repair, event-driven propagate loops, nogood watch
  layout, incremental row sums) has an estimated ceiling of about 5-10% (RESEARCH 19). HYPOTHESIS: speed has to come
  from fewer conflicts.
