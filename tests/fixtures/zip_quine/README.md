# ZIP quine for testing nested archive cycles

`r.zip` (516 bytes) contains a single entry `r.zip` identical to the archive byte for byte.
The nested archive's SHA-256 matches its ancestor's SHA-256. The scanner MUST detect the cycle
(T-032, depth and cycles), set the entry decision to `ask` with
`explanation_id = nested_archive_cycle` and mark the scan `incomplete`. The entry MUST NOT
allow `expand`.

| File | SHA-256 |
|---|---|
| `r.zip` | `fe679f71f7ed3c39b3c2c3e9284aa592223b5876802da4d3f65c90068ca076e4` |

The deterministic generator `tools/fixtures/make_zip_quine.py` uses only the Python standard
library. Run
`python -X utf8 -I tools/fixtures/make_zip_quine.py tests/fixtures/zip_quine/r.zip`. Tests use
the existing fixture. `zip_quine_regen_check` checks the generated result.

The construction follows Russ Cox's “Zip Files All The Way Down” (2010). A DEFLATE program
uses 14 equal-sized literal and repeat operations (10 bytes here). A repeat uses a fixed
Huffman block, splits the copy into parts and pads with empty blocks to the exact bit count. A
literal uses empty fixed-code blocks and a stored block. The entry contains its own CRC-32.
Since CRC is affine over GF(2), solving a 32×32 system gives the fixed point.

Keep the quine separate because the writer test scans all of `tests/fixtures/zip/` and does
not need this case.
