# ZIP: Python zipfile fixtures

Regenerate by hand: `python tools/fixtures/make_zip_fixtures.py` (Python standard library). Tests do not run the generator. The header date is fixed: 2020-01-01.

Stored, Deflate, a data descriptor for a non-seekable output, `force_zip64=True` for small entries, ZIP64 with a data descriptor. Every archive has the same three entries: `manifest.json` (format.id, version 1.0), `content/café.bin` (bytes 0…255 repeated 4 times), `generated/empty` (empty). The exact bytes and SHA-256 of the entries are in `expected.json`.

| Archive | SHA-256 |
|---|---|
| `python-stored.zip` | `a814e22946f59ce709e91226cef5d8812afe6c53acd9036b343f4b904e9f8215` |
| `python-deflate.zip` | `cf3ed763baa9572855285ae9d7ef7d042821810111ca2d797d713663bf47f683` |
| `python-descriptor.zip` | `c1e3f6c5dfa60cc02ab0b88b0fb2b8d106b0e4d8f2a2ac571a91689e8da02bed` |
| `python-force-zip64.zip` | `325828dd435e28746ea51b0865a01637bdd19144d89c62b05e725b9bb4c4d7e2` |
| `python-descriptor-zip64.zip` | `a9a6e5c06faa8286dedeeac2791a00c1c50361e2ca333d9d68802c153494d913` |
