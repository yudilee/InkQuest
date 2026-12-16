# VN smoke fixtures

These two small packs are consumed by
`scripts/run_simulator_smoke_test.py --vn` through the firmware's
`VnReaderSmokeTest`.

* `vn1_smoke.vnpack` — Ren'Py v1, 4-level grayscale, one background, two
  dialogue lines, one choice.
* `vn2_smoke.vnpack` — ChoiceScript v2, one choice, one `*gosub_scene` helper.

Regenerate them from the toolchain repository (the one containing `vncc.py`
and `cs2/cscc2.py`):

```bash
python3 tests/vn_fixtures.py --out-dir crossink/test/vn/fixtures
```

They are deterministic apart from Pillow/vncc version differences; review the
diff after regenerating.
